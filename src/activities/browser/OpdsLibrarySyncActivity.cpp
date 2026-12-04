#include "OpdsLibrarySyncActivity.h"

#include <Arduino.h>
#include <FilePublication.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <LibraryBuilder.h>
#include <LibraryIndexFile.h>
#include <Logging.h>
#include <Memory.h>
#include <OpdsFeedParser.h>
#include <OpdsJsonParser.h>
#include <ZipFile.h>

#include <cstdio>
#include <cstring>
#include <utility>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "OpdsSyncQueue.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "network/HttpDownloader.h"
#include "network/RetryBackoff.h"
#include "network/TlsRecordReserve.h"
#include "util/BookCacheUtils.h"
#include "util/OpdsDownloadFolder.h"
#include "util/OpdsFeedError.h"
#include "util/StringUtils.h"
#include "util/UrlUtils.h"

namespace fui = freeink::ui;

namespace {
constexpr char LOG_TAG[] = "OSY";
constexpr fui::ActionId ACTION_CONFIRM = 1;
constexpr fui::ActionId ACTION_CANCEL = 2;
constexpr char QUEUE_PATH[] = "/.crosspoint/opds_sync_queue.tsv";
constexpr char PAGE_PATH[] = "/.crosspoint/opds_sync_page.tsv";
constexpr size_t DOWNLOAD_BUFFER_SIZE = 2048;
// Each progress refresh costs download time: an X4 Pro sync log fitted about
// 0.6 s per refresh (20 per book at one per 5%), a third of a small book's
// transfer. Refresh at most every 10 s instead.
constexpr unsigned long DOWNLOAD_PROGRESS_INTERVAL_MS = 10000;
constexpr unsigned long CATALOGUE_PROGRESS_MIN_UPDATE_MS = 3000;
constexpr int DOWNLOAD_ATTEMPTS = 2;
constexpr unsigned long RETRY_BACKOFF_MS = 1000;
// A publication document is small; do not accept an unbounded mistaken download.
constexpr size_t MAX_PUBLICATION_BYTES = 256 * 1024;
// The low 16 bits of a metadata entry carry the library index ordinal so a
// metadata match can be checked against the card (the index may be stale).
constexpr uint64_t ORDINAL_MASK = 0xFFFFULL;

bool validateEpub(const std::string& path) {
  ZipFile zip(path);
  size_t size = 0;
  return zip.getInflatedFileSize("META-INF/container.xml", &size) && size > 0;
}

// The OPDS browser's wording for a catalogue page that could not be read,
// plus the HTTP status when it is the only clue (for example 404).
void describeFeedFailure(const HttpDownloader::DownloadError result, const OpdsParserError parseError,
                         const HttpRequestDiagnostics& diagnostics, char* out, const size_t outSize) {
  if (parseError == OpdsParserError::BUFFER_MEMORY || parseError == OpdsParserError::PARSER_MEMORY) {
    snprintf(out, outSize, "%s", tr(STR_MEMORY_ERROR));
    return;
  }
  if (parseError != OpdsParserError::NONE && (result == HttpDownloader::OK || diagnostics.callbackRejected)) {
    snprintf(out, outSize, "%s", tr(STR_PARSE_FEED_FAILED));
    return;
  }
  switch (classifyFeedFailure(diagnostics,
                              result == HttpDownloader::HTTP_ERROR || result == HttpDownloader::UNAUTHORIZED)) {
    case OpdsFeedError::Unauthorized:
      snprintf(out, outSize, "%s", tr(STR_FEED_UNAUTHORIZED));
      return;
    case OpdsFeedError::Redirected:
      snprintf(out, outSize, "%s", tr(STR_FEED_REDIRECTED));
      return;
    case OpdsFeedError::ServerError:
      snprintf(out, outSize, "%s", tr(STR_FEED_SERVER_ERROR));
      return;
    case OpdsFeedError::Unreachable:
      snprintf(out, outSize, "%s", tr(STR_FEED_UNREACHABLE));
      return;
    default:
      break;
  }
  if (diagnostics.status > 0 && diagnostics.status != 200) {
    snprintf(out, outSize, "%s (HTTP %d)", tr(STR_FETCH_FEED_FAILED), diagnostics.status);
  } else {
    snprintf(out, outSize, "%s", tr(STR_FETCH_FEED_FAILED));
  }
}

#ifdef SIMULATOR
// Deterministic two-page catalogue so the flow can be exercised without a server.
constexpr char SIM_PAGE_1[] = R"(<feed xmlns="http://www.w3.org/2005/Atom">
<link rel="next" href="/sim/all?page=2" type="application/atom+xml"/>
<entry><title>The Left Hand of Darkness</title><id>urn:sim:1</id><author><name>Ursula K. Le Guin</name></author>
<link href="/books/1.epub" rel="http://opds-spec.org/acquisition" type="application/epub+zip"/></entry>
<entry><title>Kindred</title><id>urn:sim:2</id><author><name>Octavia E. Butler</name></author>
<link href="/books/2.epub" rel="http://opds-spec.org/acquisition" type="application/epub+zip"/></entry>
</feed>)";
constexpr char SIM_PAGE_2[] = R"(<feed xmlns="http://www.w3.org/2005/Atom">
<entry><title>Frankenstein</title><id>urn:sim:3</id><author><name>Mary Shelley</name></author>
<link href="/books/3.epub" rel="http://opds-spec.org/acquisition" type="application/epub+zip"/></entry>
<entry><title>Scanned Atlas</title><id>urn:sim:4</id>
<link href="/books/4.pdf" rel="http://opds-spec.org/acquisition" type="application/pdf"/></entry>
</feed>)";
#endif

}  // namespace

OpdsLibrarySyncActivity::OpdsLibrarySyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                 OpdsServer server, std::string feedUrl, std::string feedTitle)
    : Activity("OpdsLibrarySync", renderer, mappedInput),
      server(std::move(server)),
      feedUrl(std::move(feedUrl)),
      feedTitle(std::move(feedTitle)),
      uiTarget(makeUiTarget(renderer)),
      app(uiTarget, uiTarget.deviceContext()) {}

OpdsLibrarySyncActivity::~OpdsLibrarySyncActivity() = default;

void OpdsLibrarySyncActivity::onEnter() {
  Activity::onEnter();

  phase = Phase::SCANNING;
  stopReason = StopReason::NONE;
  started = false;
  cancelRequested = false;
  goHomeAfterCancel = false;
  // Credentials are only ever sent to the configured server's origin.
  authorizationOrigin = UrlUtils::ensureProtocol(server.url);
  char serverId[OpdsSyncQueue::KEY_TEXT_SIZE];
  OpdsSyncQueue::formatKey(opds_sync::fnv1a64(authorizationOrigin), serverId);
  const std::string ledgerPath = std::string("/.crosspoint/opds_sync_") + serverId + ".txt";

  uiReady = false;
  applySharedUiTheme(app, uiTarget);
  app.on(ACTION_CONFIRM, &OpdsLibrarySyncActivity::onConfirmEvent, this);
  app.on(ACTION_CANCEL, &OpdsLibrarySyncActivity::onCancelEvent, this);
  app.setScreen(&OpdsLibrarySyncActivity::rootScreen, this);

  // One record buffer serves the ledger load and the download queue.
  recordBuffer = makeUniqueNoThrow<char[]>(OpdsSyncQueue::RECORD_BUFFER_SIZE);
  queue =
      recordBuffer ? makeUniqueNoThrow<OpdsSyncQueue>(QUEUE_PATH, PAGE_PATH, ledgerPath, recordBuffer.get()) : nullptr;
  if (!queue) {
    LOG_ERR(LOG_TAG, "OOM: sync queue");
    fail(tr(STR_MEMORY_ERROR));
    return;
  }
  // The same folder the browser downloads this server's books to: its own
  // override, else the shared default.
  if (!OpdsDownloadFolder::normalize(OpdsDownloadFolder::effective(server.downloadFolder, SETTINGS.opdsDownloadFolder),
                                     downloadFolder)) {
    LOG_ERR(LOG_TAG, "Invalid download folder");
    fail(tr(STR_OPDS_INVALID_FOLDER));
    return;
  }
  requestUpdate();
}

void OpdsLibrarySyncActivity::onExit() {
  uiReady = false;
  if (queue) queue->reset();
  libraryIndex.reset();
  presentKeys.clear();
  metadataKeys.clear();
  queue.reset();  // before the record buffer it reads through
  recordBuffer.reset();
  if (downloaded > 0) library::invalidateLibraryIndex();
  Activity::onExit();
}

bool OpdsLibrarySyncActivity::preventAutoSleep() {
  return phase == Phase::SCANNING || phase == Phase::FETCHING || phase == Phase::DOWNLOADING;
}

// ---------------------------------------------------------------------------
// Input

void OpdsLibrarySyncActivity::onConfirmEvent(const fui::ActionEvent&, void* user) {
  auto* self = static_cast<OpdsLibrarySyncActivity*>(user);
  self->app.clearTapFlash();
  self->confirmPressed();
}

void OpdsLibrarySyncActivity::onCancelEvent(const fui::ActionEvent&, void* user) {
  auto* self = static_cast<OpdsLibrarySyncActivity*>(user);
  self->app.clearTapFlash();
  self->cancelPressed();
}

void OpdsLibrarySyncActivity::confirmPressed() {
  switch (phase) {
    case Phase::CONFIRM:
      if (!queue->openForReading()) {
        fail(tr(STR_OPDS_SYNC_STORAGE_ERROR));
        return;
      }
      {
        RenderLock lock;
        currentTitle.clear();
        currentProgress = currentTotal = 0;
        phase = Phase::DOWNLOADING;
      }
      requestUpdate();
      break;
    case Phase::DONE:
    case Phase::ERROR:
      finish();
      break;
    default:
      break;
  }
}

void OpdsLibrarySyncActivity::cancelPressed() {
  switch (phase) {
    case Phase::FETCHING:
    case Phase::DOWNLOADING:
      cancelRequested = true;
      break;
    case Phase::CONFIRM:
    case Phase::DONE:
    case Phase::ERROR:
      finish();
      break;
    default:
      break;
  }
}

// Polled from inside blocking network calls, the same way the OPDS browser
// lets Back, Home or the on-screen Cancel interrupt a download.
bool OpdsLibrarySyncActivity::pollCancel() {
  if (cancelRequested) return true;
  mappedInput.update();
  if (mappedInput.wasHomeGesture()) {
    goHomeAfterCancel = true;
    cancelRequested = true;
  }
  if (mappedInput.isPressed(MappedInputManager::Button::Back) ||
      mappedInput.wasPressed(MappedInputManager::Button::Back) ||
      mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    cancelRequested = true;
  }
  if (uiReady) {
    const fui::InputSnapshot snap = touchSnapshotFrom(mappedInput);
    if (snap.touchPressed || snap.touchReleased) app.route(snap);
  }
  // app.route() can set cancelRequested through onCancelEvent() during this poll.
  // cppcheck-suppress knownConditionTrueFalse
  return cancelRequested;
}

void OpdsLibrarySyncActivity::loop() {
  if (uiReady) {
    const fui::InputSnapshot snap = touchSnapshotFrom(mappedInput);
    if (snap.touchPressed || snap.touchReleased) {
      app.route(snap);
      if (app.invalidated()) requestUpdate();
    }
  }
  if (phase == Phase::CONFIRM || phase == Phase::DONE || phase == Phase::ERROR) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      confirmPressed();
    } else if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      cancelPressed();
    }
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) cancelRequested = true;

  switch (phase) {
    case Phase::SCANNING:
      if (!started) {
        started = true;
        // Show the scanning screen before the card walk blocks this task.
        if (requestUpdateAndWait() != RequestUpdateResult::Rendered) requestUpdate(true);
        runScan();
      }
      break;
    case Phase::FETCHING:
      if (cancelRequested) {
        stopReason = StopReason::CANCELLED;
        finishWith(Phase::DONE);
      } else {
        fetchNextPage();
      }
      break;
    case Phase::DOWNLOADING:
      if (cancelRequested) {
        stopReason = StopReason::CANCELLED;
        finishWith(Phase::DONE);
      } else {
        downloadNext();
      }
      break;
    default:
      break;
  }
}

// ---------------------------------------------------------------------------
// Local library

void OpdsLibrarySyncActivity::runScan() {
  presentKeys.clear();
  metadataKeys.clear();
  localBooks = 0;

  [[maybe_unused]] const unsigned long startMs = millis();
  auto path = makeUniqueNoThrow<char[]>(SCAN_PATH_SIZE);
  auto name = makeUniqueNoThrow<char[]>(SCAN_PATH_SIZE);
  if (!path || !name) {
    LOG_ERR(LOG_TAG, "OOM: scan buffers");
    fail(tr(STR_MEMORY_ERROR));
    return;
  }
  path[0] = '/';
  path[1] = '\0';
  size_t staleLedgerEntries = 0;
  if (!scanDirectory(path.get(), 1, name.get(), 0) || !queue->loadLedger(presentKeys, staleLedgerEntries)) {
    fail(tr(STR_MEMORY_ERROR));
    return;
  }
  presentKeys.seal();
  addLibraryIndexKeys();
  LOG_INF(LOG_TAG, "Local scan: %u EPUBs, %u keys (%u stale ledger entries dropped), %u metadata entries in %lu ms",
          static_cast<unsigned>(localBooks), static_cast<unsigned>(presentKeys.size()),
          static_cast<unsigned>(staleLedgerEntries), static_cast<unsigned>(metadataKeys.size()), millis() - startMs);

  // A fresh queue for this run.
  queue->reset();
  pageUrl.clear();
  nextPageUrl = feedUrl;
  pagesFetched = catalogueBooks = unsupportedEntries = missingBooks = 0;
  lastProgressRenderMs = 0;
  phase = Phase::FETCHING;
  requestUpdate();
}

bool OpdsLibrarySyncActivity::scanDirectory(char* path, const size_t pathLen, char* name, const int depth) {
  auto dir = Storage.open(path);
  if (!dir || !dir.isDirectory()) {
    LOG_ERR(LOG_TAG, "Cannot open folder: %s", path);
    return true;  // unreadable folders are skipped, never fatal
  }
  dir.rewindDirectory();
  for (auto file = dir.openNextFile(); file; file = dir.openNextFile()) {
    file.getName(name, SCAN_PATH_SIZE);
    // Hidden entries include CrossInk's own .crosspoint cache.
    if (name[0] == '.' || strcmp(name, "System Volume Information") == 0) continue;
    if (file.isDirectory()) {
      if (depth >= MAX_SCAN_DEPTH) continue;
      const size_t nameLen = strlen(name);
      const size_t sep = (pathLen > 1) ? 1 : 0;  // root is "/"
      if (pathLen + sep + nameLen + 1 > SCAN_PATH_SIZE) continue;
      if (sep) path[pathLen] = '/';
      memcpy(path + pathLen + sep, name, nameLen + 1);
      file.close();
      const bool ok = scanDirectory(path, pathLen + sep + nameLen, name, depth + 1);
      path[pathLen] = '\0';
      if (!ok) return false;
      continue;
    }
    if (!opds_sync::isEpubFilename(name)) continue;
    ++localBooks;
    if (!presentKeys.add(opds_sync::localFilenameKey(name))) {
      LOG_ERR(LOG_TAG, "OOM: local key set at %u books", static_cast<unsigned>(localBooks));
      return false;
    }
  }
  dir.close();
  return true;
}

// Adds EPUB title/author keys from the Library index, when one exists, so
// books with unusual file names still count as present.
void OpdsLibrarySyncActivity::addLibraryIndexKeys() {
  libraryIndex = makeUniqueNoThrow<library::LibraryIndexFile>();
  if (!libraryIndex || !libraryIndex->open(library::libraryIndexPath())) {
    LOG_INF(LOG_TAG, "No usable Library index; matching by file name only");
    libraryIndex.reset();
    return;
  }
  std::string name;
  std::string title;
  std::string author;
  const uint16_t count = libraryIndex->bookCount();
  for (uint16_t ordinal = 0; ordinal < count; ++ordinal) {
    library::ClixRecord record{};
    if (!libraryIndex->readRecord(ordinal, record)) break;
    if (!libraryIndex->readName(record, name) || !opds_sync::isEpubFilename(name)) continue;
    if (!libraryIndex->readTitle(record, title) || !libraryIndex->readAuthor(record, author)) continue;
    const uint64_t key = opds_sync::metadataKey(title, author);
    if (key == 0) continue;
    if (!metadataKeys.add((key & ~ORDINAL_MASK) | ordinal)) {
      // Matching still works by file name; this layer is an extra.
      LOG_ERR(LOG_TAG, "OOM: metadata keys; continuing without them");
      metadataKeys.clear();
      libraryIndex.reset();
      return;
    }
  }
  metadataKeys.seal();
  if (metadataKeys.size() == 0) libraryIndex.reset();
}

// ---------------------------------------------------------------------------
// Catalogue walk

std::string OpdsLibrarySyncActivity::downloadPathFor(const std::string& title, const std::string& author) const {
  std::string path = downloadFolder;
  if (path != "/") path += '/';
  path += StringUtils::sanitizeFilename(
      opds_sync::bookFilenameBase(title, author, server.filenameFormat == OpdsFilenameFormat::TITLE_AUTHOR));
  path += ".epub";
  return path;
}

bool OpdsLibrarySyncActivity::metadataPresent(const uint64_t key) {
  if (key == 0 || !libraryIndex) return false;
  const uint64_t target = key & ~ORDINAL_MASK;
  std::string path;
  for (size_t i = metadataKeys.lowerBound(target); i < metadataKeys.size(); ++i) {
    const uint64_t entry = metadataKeys.at(i);
    if ((entry & ~ORDINAL_MASK) != target) break;
    library::ClixRecord record{};
    // The index can lag behind the card; only a file that is still there counts.
    if (libraryIndex->readRecord(static_cast<uint16_t>(entry & ORDINAL_MASK), record) &&
        libraryIndex->readPath(record, path) && Storage.exists(path.c_str())) {
      return true;
    }
  }
  return false;
}

bool OpdsLibrarySyncActivity::isPresent(const OpdsEntry& entry, const std::string& absoluteHref) {
  if (presentKeys.contains(opds_sync::remoteIdentityKey(entry.id, absoluteHref))) return true;

  opds_sync::CandidateKeys candidates;
  candidates.addBookNames(entry.title, entry.author, entry.href);
  // The exact names the downloader writes, which sanitising may have shortened.
  candidates.addStem(StringUtils::sanitizeFilename(opds_sync::bookFilenameBase(entry.title, entry.author, false)));
  candidates.addStem(StringUtils::sanitizeFilename(opds_sync::bookFilenameBase(entry.title, entry.author, true)));
  for (size_t i = 0; i < candidates.size(); ++i) {
    if (presentKeys.contains(candidates[i])) return true;
  }
  return metadataPresent(opds_sync::metadataKey(entry.title, entry.author));
}

bool OpdsLibrarySyncActivity::onCatalogueEntry(void* context, OpdsEntry& entry) {
  auto* self = static_cast<OpdsLibrarySyncActivity*>(context);
  if (entry.type != OpdsEntryType::BOOK) return true;  // sub-catalogues are not followed
  // OPDS 2: an indirect acquisition, or a publication listed only by its
  // details document, is resolved to its EPUB link before downloading, as the
  // browser does. Purchase and LCP entries never reach the sink.
  const bool publicationDocument = entry.indirect || entry.href.empty();
  const std::string& link = entry.href.empty() ? entry.selfHref : entry.href;
  if (link.empty()) return true;  // counted as an entry without an EPUB
  ++self->pageBooks;

  const std::string absoluteHref = UrlUtils::resolveReference(self->pageUrl, link);
  if (self->isPresent(entry, absoluteHref)) return true;

  if (!self->queue->appendPageRecord(opds_sync::remoteIdentityKey(entry.id, absoluteHref), publicationDocument,
                                     absoluteHref, entry.title, entry.author)) {
    self->pageWriteFailed = true;
    return false;
  }
  ++self->pageMissing;
  return true;
}

void OpdsLibrarySyncActivity::fetchNextPage() {
  if (nextPageUrl.empty()) {
    finishCatalogue();
    return;
  }
  if (pagesFetched >= MAX_PAGES) {
    LOG_ERR(LOG_TAG, "Catalogue exceeds %u pages", static_cast<unsigned>(MAX_PAGES));
    fail(tr(STR_OPDS_SYNC_TOO_MANY_PAGES));
    return;
  }
  const uint64_t pageKey = opds_sync::fnv1a64(nextPageUrl);
  for (size_t i = 0; i < pagesFetched; ++i) {
    if (visitedPages[i] == pageKey) {
      LOG_ERR(LOG_TAG, "Pagination repeated %s", UrlUtils::forLog(nextPageUrl).c_str());
      fail(tr(STR_OPDS_SYNC_PAGINATION_LOOP));
      return;
    }
  }
  pageUrl = nextPageUrl;
  LOG_DBG(LOG_TAG, "Page %u: %s", static_cast<unsigned>(pagesFetched + 1), UrlUtils::forLog(pageUrl).c_str());

  std::string pageNext;
  size_t pageSeen = 0;
  size_t pageNavigation = 0;
  bool pageOk = false;
  auto result = HttpDownloader::OK;
  OpdsParserError parseError = OpdsParserError::NONE;
  HttpRequestDiagnostics diagnostics;
  bool cancelledInBackoff = false;
  for (int attempt = 1; attempt <= PAGE_ATTEMPTS && !pageOk; ++attempt) {
    if (attempt > 1 && retryBackoff(RETRY_BACKOFF_MS * (attempt - 1), [this] { return pollCancel(); })) {
      cancelledInBackoff = true;
      break;
    }
    // Best effort on X3/X4: the block may have been returned by an earlier
    // connection whose server accepted small records.
    TlsRecordReserve::acquire();
    // Each page opens a fresh HTTPS connection; on X3/X4 the largest free
    // block decides whether it and the parser fit.
    LOG_INF(LOG_TAG, "Page %u attempt %d: heap free=%u largest=%u", static_cast<unsigned>(pagesFetched + 1), attempt,
            static_cast<unsigned>(ESP.getFreeHeap()), static_cast<unsigned>(ESP.getMaxAllocHeap()));
    pageBooks = pageMissing = 0;
    pageWriteFailed = false;
    if (!queue->beginPage()) {
      fail(tr(STR_OPDS_SYNC_STORAGE_ERROR));
      return;
    }
    // Sniffs Atom (OPDS 1) or JSON (OPDS 2) and allocates only that parser.
    OpdsFeedParser parser(&OpdsLibrarySyncActivity::onCatalogueEntry, this);
    parser.setPreferredLanguage(I18n::getInstance().getCode());

#ifdef SIMULATOR
    const char* simFeed = pagesFetched == 0 ? SIM_PAGE_1 : SIM_PAGE_2;
    parser.write(reinterpret_cast<const uint8_t*>(simFeed), strlen(simFeed));
    diagnostics = HttpRequestDiagnostics{};
    result = HttpDownloader::OK;
#else
    {
      // As the browser's fetchFeed() does: the catalogue client sends the
      // login only once the server asks for Basic authentication, and the
      // scoped session lets that second request reuse the connection where
      // the heap allows (it falls back to one connection per request on
      // X3/X4). The session ends here, before the page is processed.
      HttpDownloader::Session requestSession;
      HttpDownloader::DownloadOptions options;
      options.transport = HttpDownloader::Transport::WOLFSSL;
      options.authorizationOrigin = authorizationOrigin;
      options.shouldCancel = [this] { return pollCancel(); };
      options.session = &requestSession;
      result = catalogClient.get(
          pageUrl,
          // Rejecting the chunk stops the transfer as soon as the page is unusable.
          [&parser](const uint8_t* data, const size_t len) { return parser.write(data, len) == len; }, server.username,
          server.password, std::move(options), &diagnostics);
    }
#endif
    if (result == HttpDownloader::OK) parser.flush();

    const bool closed = queue->endPage();
    if (result == HttpDownloader::ABORTED && cancelRequested) {
      stopReason = StopReason::CANCELLED;
      if (goHomeAfterCancel) {
        onGoHome();
        return;
      }
      mappedInput.suppressNextBackRelease();
      finishWith(Phase::DONE);
      return;
    }
    if (pageWriteFailed || (result == HttpDownloader::OK && !closed)) {
      fail(tr(STR_OPDS_SYNC_STORAGE_ERROR));
      return;
    }
    parseError = parser.getErrorReason();
    if (result == HttpDownloader::OK && parseError == OpdsParserError::NONE) {
      pageOk = true;
      pageNext = parser.getNextPageUrl();
      pageSeen = parser.getEntriesSeen();
      pageNavigation = parser.getNavigationEntriesSeen();
      if (parser.hasGroupedPublications()) {
        LOG_INF(LOG_TAG, "Page %u: grouped previews skipped", static_cast<unsigned>(pagesFetched + 1));
      }
    } else {
      const bool outOfMemory =
          parseError == OpdsParserError::BUFFER_MEMORY || parseError == OpdsParserError::PARSER_MEMORY;
      LOG_ERR(LOG_TAG, "Page %u attempt %d failed (http %d, status %d, parse %d, heap free=%u largest=%u)",
              static_cast<unsigned>(pagesFetched + 1), attempt, static_cast<int>(result), diagnostics.status,
              static_cast<int>(parseError), static_cast<unsigned>(ESP.getFreeHeap()),
              static_cast<unsigned>(ESP.getMaxAllocHeap()));
      // A rejected login, a missing page or a malformed feed will not change
      // on retry. A parser that ran out of memory may fit once this attempt's
      // connection and buffers are gone, so it is retried like a network
      // failure.
      if (!outOfMemory &&
          (diagnostics.callbackRejected ||
           (result != HttpDownloader::OK && !HttpDownloader::isRetryable(result, diagnostics.status)))) {
        break;
      }
    }
  }

  if (cancelledInBackoff) {
    stopReason = StopReason::CANCELLED;
    if (goHomeAfterCancel) {
      onGoHome();
      return;
    }
    mappedInput.suppressNextBackRelease();
    finishWith(Phase::DONE);
    return;
  }
  if (!pageOk) {
    // library-sync stops before downloading anything when the catalogue
    // cannot be read completely; partial results would look like a full sync.
    char message[96];
    describeFeedFailure(result, parseError, diagnostics, message, sizeof(message));
    fail(message);
    return;
  }
  if (!queue->commitPage(pageMissing)) {
    fail(tr(STR_OPDS_SYNC_STORAGE_ERROR));
    return;
  }

  visitedPages[pagesFetched++] = pageKey;
  catalogueBooks += pageBooks;
  missingBooks += pageMissing;
  // Entries that were neither a book with an EPUB nor a link to another
  // feed: PDF-only books, and OPDS 2 purchase or LCP publications.
  const size_t pageUsable = pageBooks + pageNavigation;
  unsupportedEntries += pageSeen > pageUsable ? pageSeen - pageUsable : 0;
  nextPageUrl = pageNext.empty() ? std::string() : UrlUtils::resolveReference(pageUrl, pageNext);

  if (nextPageUrl.empty()) {
    finishCatalogue();
    return;
  }
  const unsigned long now = millis();
  if (lastProgressRenderMs == 0 || now - lastProgressRenderMs >= CATALOGUE_PROGRESS_MIN_UPDATE_MS) {
    lastProgressRenderMs = now;
    requestUpdate();
  }
}

void OpdsLibrarySyncActivity::finishCatalogue() {
  // Metadata checks are done; release the index handle before downloading.
  libraryIndex.reset();
  metadataKeys.clear();
  LOG_INF(LOG_TAG, "Catalogue: %u pages, %u books, %u missing, %u without EPUB", static_cast<unsigned>(pagesFetched),
          static_cast<unsigned>(catalogueBooks), static_cast<unsigned>(missingBooks),
          static_cast<unsigned>(unsupportedEntries));
  phase = missingBooks > 0 ? Phase::CONFIRM : Phase::DONE;
  requestUpdate();
}

// ---------------------------------------------------------------------------
// Downloads

// Follows OPDS 2 publication documents to a direct EPUB link, as the browser's
// loadPublication() does. On success `url` is the EPUB link.
bool OpdsLibrarySyncActivity::resolvePublication(std::string& url) {
#ifdef SIMULATOR
  (void)url;
  return true;
#else
  for (int hop = 0; hop < MAX_PUBLICATION_HOPS; ++hop) {
    // One entry and its parser, freed before the book download allocates.
    auto detail = makeUniqueNoThrow<OpdsEntry>();
    auto parser = detail ? makeUniqueNoThrow<OpdsJsonParser>(detail.get(), 1, true) : nullptr;
    if (!parser) {
      LOG_ERR(LOG_TAG, "OOM: publication parser");
      return false;
    }
    parser->setPreferredLanguage(I18n::getInstance().getCode());
    HttpDownloader::DownloadOptions options;
    options.transport = HttpDownloader::Transport::WOLFSSL;
    options.authorizationOrigin = authorizationOrigin;
    options.shouldCancel = [this] { return pollCancel(); };
    size_t received = 0;
    const auto result = catalogClient.get(
        url,
        [&parser, &received](const uint8_t* data, const size_t length) {
          if (length > MAX_PUBLICATION_BYTES - received) return false;
          received += length;
          return parser->write(data, length) == length;
        },
        server.username, server.password, std::move(options));
    if (result == HttpDownloader::ABORTED) return false;
    parser->flush();
    if (result != HttpDownloader::OK || parser->error() || parser->getEntryCount() != 1 || detail->href.empty() ||
        detail->unsupportedAcquisition) {
      LOG_ERR(LOG_TAG, "Publication document has no EPUB link (http %d): %s", static_cast<int>(result),
              UrlUtils::forLog(url).c_str());
      return false;
    }
    url = UrlUtils::resolveReference(url, detail->href);
    if (!detail->indirect) return true;
  }
  LOG_ERR(LOG_TAG, "Publication links nest more than %d deep", MAX_PUBLICATION_HOPS);
  return false;
#endif
}

void OpdsLibrarySyncActivity::downloadNext() {
  OpdsSyncQueue::Record record;
  const size_t skippedBefore = queue->skippedRecords();
  const bool haveRecord = queue->next(record);
  // Damaged queue records count as failed books.
  failed += queue->skippedRecords() - skippedBefore;
  if (!haveRecord) {
    finishWith(Phase::DONE);
    return;
  }
  ++queueIndex;
  std::string& identity = record.identity;
  std::string& url = record.url;
  const std::string& title = record.title;
  const std::string& author = record.author;
  const bool publicationDocument = record.publicationDocument;

  const std::string path = downloadPathFor(title, author);
  // With Use Server Filename the final name is known only from the response;
  // the downloader then checks that name (FILE_EXISTS) before writing.
  if (!server.useServerFilename) {
    // Recover an interrupted replacement before deciding whether the book
    // exists, as the browser's requestDownload() does.
    if (!FilePublication::recover()) {
      LOG_ERR(LOG_TAG, "Could not recover an interrupted transfer");
      ++failed;
      return;
    }
    // Never replace a file: a book that reached this name some other way (or
    // a catalogue that lists the same book twice) is left as it is.
    if (Storage.exists(path.c_str())) {
      ++alreadyPresent;
      requestUpdate();
      return;
    }
  }
  if (downloadFolder != "/" && !downloadFolder.empty() && !Storage.mkdir(downloadFolder.c_str()) &&
      !Storage.exists(downloadFolder.c_str())) {
    LOG_ERR(LOG_TAG, "Could not create download folder %s", downloadFolder.c_str());
    fail(tr(STR_DOWNLOAD_FAILED));
    return;
  }

  {
    // render() reads the title on the render task.
    RenderLock lock;
    currentTitle = title;
    currentProgress = currentTotal = 0;
  }
  requestUpdate(true);

  if (publicationDocument && !resolvePublication(url)) {
    if (cancelRequested) {
      stopReason = StopReason::CANCELLED;
      if (goHomeAfterCancel) {
        onGoHome();
        return;
      }
      mappedInput.suppressNextBackRelease();
      finishWith(Phase::DONE);
      return;
    }
    ++failed;
    requestUpdate();
    return;
  }

#ifdef SIMULATOR
  (void)validateEpub;
  ++downloaded;
  queue->appendLedger(identity, path);
  return;
#else
  LOG_INF(LOG_TAG, "Book %u of %u: %s", static_cast<unsigned>(queueIndex), static_cast<unsigned>(missingBooks),
          title.c_str());
  LOG_DBG(LOG_TAG, "Downloading %s -> %s", UrlUtils::forLog(url).c_str(), path.c_str());
  HttpDownloader::DownloadOptions options;
  options.shouldCancel = [this] { return pollCancel(); };
  options.bufferSize = DOWNLOAD_BUFFER_SIZE;
  options.transport = HttpDownloader::Transport::WOLFSSL;
  options.authorizationOrigin = authorizationOrigin;
  // Bulk transfer: keep one full-record TLS buffer for the whole book, as the
  // browser's downloads do. On X3/X4 it borrows TlsRecordReserve's block.
  options.reserveFullRecord = true;
  options.stageAsPart = true;
  options.useServerFilename = server.useServerFilename;
  std::string resolvedPath;
  options.resolvedPath = &resolvedPath;
  options.checkFreeSpace = true;
  options.freeSpaceEstimate = &freeSpaceEstimate;
  options.validate = &validateEpub;

  int lastRenderedPercent = -1;
  unsigned long lastUpdateMs = 0;
  bool cancelFlag = false;
  int responseStatus = 0;
  options.responseStatus = &responseStatus;
  HttpDownloader::DownloadError result = HttpDownloader::HTTP_ERROR;
  for (int attempt = 1;; ++attempt) {
    lastRenderedPercent = -1;
    // See fetchNextPage(): a book may come from a host other than the catalogue's.
    TlsRecordReserve::acquire();
    result = HttpDownloader::downloadToFile(
        url, path,
        [this, &lastRenderedPercent, &lastUpdateMs](const size_t done, const size_t total) {
          currentProgress = done;
          currentTotal = total;
          const int percent = total > 0 ? static_cast<int>(static_cast<uint64_t>(done) * 100 / total) : 0;
          const unsigned long now = millis();
          if (lastRenderedPercent < 0 || now - lastUpdateMs >= DOWNLOAD_PROGRESS_INTERVAL_MS) {
            lastRenderedPercent = percent;
            lastUpdateMs = now;
            requestUpdate(true);
          }
        },
        &cancelFlag, server.username, server.password, options);
    if (result == HttpDownloader::OK || attempt >= DOWNLOAD_ATTEMPTS ||
        !HttpDownloader::isRetryable(result, responseStatus)) {
      break;
    }
    LOG_ERR(LOG_TAG, "Download attempt %d/%d failed (status %d); retrying: %s", attempt, DOWNLOAD_ATTEMPTS,
            responseStatus, title.c_str());
    if (retryBackoff(RETRY_BACKOFF_MS, [this] { return pollCancel(); })) {
      result = HttpDownloader::ABORTED;
      break;
    }
  }

  switch (result) {
    case HttpDownloader::OK:
      ++downloaded;
      // A cache may survive from an earlier copy at this path; keep its
      // reading position and stats, as the browser does.
      if (!clearBookCachePreservingUserState(resolvedPath, true)) {
        LOG_ERR(LOG_TAG, "Book saved but cache refresh failed: %s", resolvedPath.c_str());
      }
      queue->appendLedger(identity, resolvedPath);
      break;
    case HttpDownloader::FILE_EXISTS:
      // Use Server Filename: the server's name for this book is already on
      // the card. Never replaced; remembered so the next sync skips it early.
      LOG_INF(LOG_TAG, "Already on the card as %s", resolvedPath.c_str());
      ++alreadyPresent;
      queue->appendLedger(identity, resolvedPath);
      break;
    case HttpDownloader::ABORTED:
      stopReason = StopReason::CANCELLED;
      if (goHomeAfterCancel) {
        onGoHome();
        return;
      }
      mappedInput.suppressNextBackRelease();
      finishWith(Phase::DONE);
      return;
    case HttpDownloader::INSUFFICIENT_SPACE:
      stopReason = StopReason::SD_FULL;
      finishWith(Phase::DONE);
      return;
    default:
      // Like library-sync, one bad book does not stop the rest.
      LOG_ERR(LOG_TAG, "Download failed (%d): %s", static_cast<int>(result), title.c_str());
      ++failed;
      break;
  }
  requestUpdate();
#endif
}

// ---------------------------------------------------------------------------
// State changes

void OpdsLibrarySyncActivity::finishWith(const Phase next) {
  if (queue) queue->reset();
  libraryIndex.reset();
  phase = next;
  requestUpdate();
}

void OpdsLibrarySyncActivity::fail(const char* message) {
  {
    RenderLock lock;
    errorMessage = message ? message : "";
  }
  finishWith(Phase::ERROR);
}

// ---------------------------------------------------------------------------
// Rendering

void OpdsLibrarySyncActivity::rootScreen(UiApp::ScreenType& screen, void* user) {
  auto* self = static_cast<OpdsLibrarySyncActivity*>(user);
  self->buildHeader(screen);
  self->buildBody(screen);
}

void OpdsLibrarySyncActivity::buildHeader(UiApp::ScreenType& screen) {
  screen.takeBottom(static_cast<int16_t>(UITheme::getButtonHintsReserve(renderer)));
  fui::HeaderProps header;
  header.title = tr(STR_OPDS_LIBRARY_SYNC);
  header.borderEdges = fui::EdgeBottom;
  screen.header(header);
  screen.spacer(static_cast<int16_t>(UITheme::getInstance().getMetrics().verticalSpacing));
}

void OpdsLibrarySyncActivity::addLine(UiApp::ScreenType& screen, const char* text, const bool title) {
  fui::TextStyle style = screen.theme().bodyText;
  style.align = fui::TextAlign::Center;
  style.bold = title;
  const int16_t lh = screen.target().lineHeight(style.font);
  screen.target().text(screen.takeTop(lh, screen.theme().spaceMd), text, style);
}

void OpdsLibrarySyncActivity::buildBody(UiApp::ScreenType& screen) {
  const auto& theme = screen.theme();
  const int16_t lh = screen.target().lineHeight(theme.bodyText.font);
  const int16_t gap = theme.spaceMd;
  const int16_t btnH = theme.rowHeight;
  char line[160];

  // Count lines first so the block can be centred vertically.
  int lines = 0;
  bool showBar = false;
  int buttons = 0;
  switch (phase) {
    case Phase::SCANNING:
      lines = 2;
      break;
    case Phase::FETCHING:
      lines = 3;
      buttons = 1;
      break;
    case Phase::CONFIRM:
      lines = unsupportedEntries > 0 ? 4 : 3;
      buttons = 2;
      break;
    case Phase::DOWNLOADING:
      lines = 3;
      showBar = true;
      buttons = 1;
      break;
    case Phase::DONE:
      lines = 5;
      buttons = 1;
      break;
    case Phase::ERROR:
      lines = 2;
      buttons = 1;
      break;
  }
  const int16_t blockH = static_cast<int16_t>(lines * (lh + gap) + (showBar ? 16 + gap : 0) + (buttons > 0 ? btnH : 0));
  const fui::Rect body = screen.body();
  if (body.height > blockH) screen.spacer(static_cast<int16_t>((body.height - blockH) / 2));

  const char* folder = downloadFolder.empty() ? "/" : downloadFolder.c_str();
  switch (phase) {
    case Phase::SCANNING:
      addLine(screen, tr(STR_OPDS_SYNC_SCANNING_DEVICE), true);
      addLine(screen, feedTitle.c_str());
      break;
    case Phase::FETCHING:
      addLine(screen, tr(STR_OPDS_SYNC_CHECKING_CATALOGUE), true);
      addLine(screen, feedTitle.c_str());
      snprintf(line, sizeof(line), tr(STR_OPDS_SYNC_CATALOGUE_PROGRESS_FORMAT), static_cast<unsigned>(pagesFetched),
               static_cast<unsigned>(catalogueBooks), static_cast<unsigned>(missingBooks));
      addLine(screen, line);
      break;
    case Phase::CONFIRM:
      snprintf(line, sizeof(line), tr(STR_OPDS_SYNC_MISSING_SUMMARY_FORMAT), static_cast<unsigned>(missingBooks),
               static_cast<unsigned>(catalogueBooks));
      addLine(screen, line, true);
      addLine(screen, feedTitle.c_str());
      snprintf(line, sizeof(line), tr(STR_OPDS_SYNC_DOWNLOAD_TO_FORMAT), folder);
      addLine(screen, line);
      if (unsupportedEntries > 0) {
        snprintf(line, sizeof(line), tr(STR_OPDS_SYNC_UNSUPPORTED_FORMAT), static_cast<unsigned>(unsupportedEntries));
        addLine(screen, line);
      }
      break;
    case Phase::DOWNLOADING: {
      snprintf(line, sizeof(line), tr(STR_OPDS_SYNC_DOWNLOADING_PROGRESS_FORMAT), static_cast<unsigned>(queueIndex),
               static_cast<unsigned>(missingBooks));
      addLine(screen, line, true);
      addLine(screen, currentTitle.c_str());
      const fui::Rect bar = screen.takeTop(16, gap).inset(fui::Insets{0, 50, 0, 50});
      if (currentTotal > 0) {
        fui::ProgressBarProps progress;
        progress.value = static_cast<int32_t>(currentProgress);
        progress.max = static_cast<int32_t>(currentTotal);
        progress.border = fui::Paint::solid(fui::Color::Black);
        progress.borderWidth = 1;
        fui::progressBar(screen.frame(), bar, progress);
      }
      snprintf(line, sizeof(line), tr(STR_OPDS_SYNC_DOWNLOAD_COUNTS_FORMAT), static_cast<unsigned>(downloaded),
               static_cast<unsigned>(failed));
      addLine(screen, line);
      break;
    }
    case Phase::DONE:
      if (stopReason == StopReason::CANCELLED) {
        addLine(screen, tr(STR_OPDS_SYNC_CANCELLED), true);
      } else if (stopReason == StopReason::SD_FULL) {
        addLine(screen, tr(STR_SD_CARD_FULL), true);
      } else if (missingBooks == 0) {
        addLine(screen, tr(STR_OPDS_SYNC_UP_TO_DATE), true);
      } else {
        addLine(screen, tr(STR_OPDS_SYNC_COMPLETE), true);
      }
      addLine(screen, feedTitle.c_str());
      snprintf(line, sizeof(line), tr(STR_OPDS_SYNC_RESULT_DOWNLOADED_FORMAT), static_cast<unsigned>(downloaded));
      addLine(screen, line);
      // Books matched during the catalogue walk, plus queued ones that turned
      // out to exist by the time their turn came.
      snprintf(line, sizeof(line), tr(STR_OPDS_SYNC_RESULT_PRESENT_FORMAT),
               static_cast<unsigned>(catalogueBooks - missingBooks + alreadyPresent));
      addLine(screen, line);
      snprintf(line, sizeof(line), tr(STR_OPDS_SYNC_RESULT_FAILED_FORMAT), static_cast<unsigned>(failed));
      addLine(screen, line);
      break;
    case Phase::ERROR:
      addLine(screen, tr(STR_ERROR_MSG), true);
      addLine(screen, errorMessage.c_str());
      break;
  }

  if (buttons == 0) return;
  const fui::Rect btnArea = screen.takeTop(btnH);
  if (buttons == 1) {
    const int16_t btnW = static_cast<int16_t>(btnArea.width / 3);
    fui::ButtonProps button;
    const bool cancels = phase == Phase::FETCHING || phase == Phase::DOWNLOADING;
    button.label = cancels ? tr(STR_CANCEL) : tr(STR_OK);
    button.action = cancels ? ACTION_CANCEL : ACTION_CONFIRM;
    screen.button(button,
                  fui::Rect{static_cast<int16_t>(btnArea.x + (btnArea.width - btnW) / 2), btnArea.y, btnW, btnH});
    return;
  }
  const int16_t btnW = static_cast<int16_t>(btnArea.width / 3);
  const int16_t spacing = static_cast<int16_t>(btnArea.width / 12);
  const int16_t left = static_cast<int16_t>(btnArea.x + (btnArea.width - btnW * 2 - spacing) / 2);
  fui::ButtonProps cancel;
  cancel.label = tr(STR_CANCEL);
  cancel.action = ACTION_CANCEL;
  screen.button(cancel, fui::Rect{left, btnArea.y, btnW, btnH});
  fui::ButtonProps download;
  download.label = tr(STR_DOWNLOAD);
  download.action = ACTION_CONFIRM;
  screen.button(download, fui::Rect{static_cast<int16_t>(left + btnW + spacing), btnArea.y, btnW, btnH});
}

void OpdsLibrarySyncActivity::render(RenderLock&&) {
  renderer.clearScreen();

  MappedInputManager::Labels labels;
  switch (phase) {
    case Phase::FETCHING:
    case Phase::DOWNLOADING:
      labels = mappedInput.mapLabels(tr(STR_CANCEL), "", "", "");
      break;
    case Phase::CONFIRM:
      labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_CANCEL)), tr(STR_DOWNLOAD), "", "");
      break;
    case Phase::DONE:
    case Phase::ERROR:
      labels = mappedInput.mapLabels(mappedInput.withBackArrow(tr(STR_BACK)), tr(STR_OK), "", "");
      break;
    default:
      labels = mappedInput.mapLabels("", "", "", "");
      break;
  }
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  uiReady = false;
  renderUiApp(app, uiTarget);
  uiReady = true;
  renderer.displayBuffer(screenTransitionRefresh.modeFor(static_cast<uint8_t>(phase)));
}
