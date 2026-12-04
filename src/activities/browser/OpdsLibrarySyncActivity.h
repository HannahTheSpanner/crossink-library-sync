#pragma once

#include <FreeInkApp.h>
#include <FreeInkUIGfxRenderer.h>
#include <HalStorage.h>
#include <OpdsLibraryMatch.h>
#include <OpdsParser.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "OpdsServerStore.h"
#include "activities/Activity.h"
#include "activities/ScreenTransitionRefresh.h"
#include "network/OpdsCatalogClient.h"

namespace library {
class LibraryIndexFile;
}
class OpdsSyncQueue;

/**
 * Bulk "sync missing books" for an OPDS catalogue, ported from the KOReader
 * library-sync plugin.
 *
 * The flow is the plugin's: index what is already on the card, walk every
 * page of the chosen acquisition feed, queue each EPUB that has no local
 * match, confirm the count with the user, then download the queue one book at
 * a time. Nothing is deleted or replaced: books already on the card (by file
 * name, EPUB metadata, or an earlier sync of the same server entry) are left
 * alone.
 *
 * Downloads follow the server's OPDS settings exactly as the browser does:
 * its download folder and, when Use Server Filename is on, the server's file
 * name. Atom (OPDS 1) and JSON (OPDS 2) catalogues are both supported; an
 * OPDS 2 publication without a direct EPUB link is resolved through its
 * publication document when its turn to download comes.
 *
 * Memory stays flat regardless of catalogue size. Feed pages are parsed in
 * streaming mode, the missing-book queue and the per-server ledger live on
 * the SD card (OpdsSyncQueue), and the only structure that scales with the
 * library is a sorted array of 8-byte keys for the local books.
 */
class OpdsLibrarySyncActivity final : public Activity {
 public:
  OpdsLibrarySyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, OpdsServer server,
                          std::string feedUrl, std::string feedTitle);
  ~OpdsLibrarySyncActivity() override;

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override;

 private:
  enum class Phase : uint8_t { SCANNING, FETCHING, CONFIRM, DOWNLOADING, DONE, ERROR };
  enum class StopReason : uint8_t { NONE, CANCELLED, SD_FULL };

  using UiApp = freeink::ui::FreeInkApp<8, 4>;

  // Safety limits carried over from library-sync. A feed that loops or never
  // ends must not keep the radio up forever.
  static constexpr size_t MAX_PAGES = 200;
  static constexpr int PAGE_ATTEMPTS = 3;
  // OPDS 2 indirect acquisitions, as the browser follows them.
  static constexpr int MAX_PUBLICATION_HOPS = 4;
  static constexpr int MAX_SCAN_DEPTH = 6;
  static constexpr size_t SCAN_PATH_SIZE = 256;

  OpdsServer server;
  std::string feedUrl;
  std::string feedTitle;
  std::string authorizationOrigin;
  // Sign-in state for this sync's catalogue requests, negotiated as the
  // browser does: the login is sent once the server asks for it, then with
  // every later page. Book downloads pass the login to HttpDownloader directly.
  OpdsCatalogClient catalogClient;
  // The server's effective download folder, normalised ("" or "/" is the SD root).
  std::string downloadFolder;

  freeink::ui::GfxRendererTarget uiTarget;  // must precede `app`: the app holds a reference to it
  UiApp app;
  std::atomic<bool> uiReady{false};
  ScreenTransitionRefresh screenTransitionRefresh;

  Phase phase = Phase::SCANNING;
  StopReason stopReason = StopReason::NONE;
  bool started = false;
  bool cancelRequested = false;
  bool goHomeAfterCancel = false;
  std::string errorMessage;

  // What is already on the card: file name and synced-identity keys.
  opds_sync::KeySet presentKeys;
  // EPUB title/author keys from the Library index, each tagged with its index
  // ordinal so a match can be confirmed against the card before it counts.
  opds_sync::KeySet metadataKeys;
  std::unique_ptr<library::LibraryIndexFile> libraryIndex;
  size_t localBooks = 0;

  // Catalogue walk.
  std::string pageUrl;
  std::string nextPageUrl;
  uint64_t visitedPages[MAX_PAGES] = {};
  size_t pagesFetched = 0;
  size_t catalogueBooks = 0;
  size_t unsupportedEntries = 0;
  size_t missingBooks = 0;
  // Per-attempt counters, committed only when the whole page arrived.
  size_t pageBooks = 0;
  size_t pageMissing = 0;
  bool pageWriteFailed = false;
  unsigned long lastProgressRenderMs = 0;

  // The SD-card queue and ledger; `recordBuffer` is the one buffer they read
  // through, so it must outlive `queue`.
  std::unique_ptr<char[]> recordBuffer;
  std::unique_ptr<OpdsSyncQueue> queue;
  size_t queueIndex = 0;
  std::string currentTitle;
  size_t currentProgress = 0;
  size_t currentTotal = 0;
  size_t downloaded = 0;
  size_t failed = 0;
  size_t alreadyPresent = 0;
  // Free SD space, counted for the first book and then estimated, so the
  // slow free-cluster count does not run before every book (see
  // HttpDownloader::DownloadOptions::freeSpaceEstimate).
  uint64_t freeSpaceEstimate = 0;

  static void rootScreen(UiApp::ScreenType& screen, void* user);
  static void onConfirmEvent(const freeink::ui::ActionEvent& event, void* user);
  static void onCancelEvent(const freeink::ui::ActionEvent& event, void* user);
  static bool onCatalogueEntry(void* context, OpdsEntry& entry);

  void buildHeader(UiApp::ScreenType& screen);
  void buildBody(UiApp::ScreenType& screen);
  void addLine(UiApp::ScreenType& screen, const char* text, bool title = false);

  void confirmPressed();
  void cancelPressed();
  bool pollCancel();

  void runScan();
  bool scanDirectory(char* path, size_t pathLen, char* name, int depth);
  void addLibraryIndexKeys();
  void fetchNextPage();
  void finishCatalogue();
  void downloadNext();
  bool resolvePublication(std::string& url);
  bool isPresent(const OpdsEntry& entry, const std::string& absoluteHref);
  bool metadataPresent(uint64_t key);
  std::string downloadPathFor(const std::string& title, const std::string& author) const;
  void finishWith(Phase next);
  void fail(const char* message);
};
