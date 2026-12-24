from pathlib import Path

Import("env")


PROJECT_DIR = Path(env.subst("$PROJECT_DIR"))
MARKER = "/* CrossPoint wolfSSL compatibility overrides */"
OVERRIDES = f"""

{MARKER}
#undef NO_DH
#ifndef HAVE_FFDHE_2048
#define HAVE_FFDHE_2048
#endif
#undef FP_MAX_BITS
#define FP_MAX_BITS 8192
/* Arduino-wolfSSL turns on DEBUG_WOLFSSL, which compiles every WOLFSSL_MSG and
   WOLFSSL_ENTER trace string into flash. Keep it only for FREEINK_WOLFSSL_DEBUG. */
#ifndef FREEINK_WOLFSSL_DEBUG
#undef DEBUG_WOLFSSL
#endif
"""


def patch_user_settings(path: Path) -> None:
    original_text = path.read_text()
    text = original_text
    if MARKER in text:
        text = text.split(MARKER, 1)[0].rstrip()
    patched_text = text.rstrip() + OVERRIDES + "\n"
    if original_text == patched_text:
        return
    path.write_text(patched_text)
    print(f"Patched wolfSSL settings: {path.relative_to(PROJECT_DIR)}")


# Keep only SecureClient's explicit full-record reservation (CrossPoint #4576).
# Other buffers follow wolfSSL's normal shrink rules, so consumed handshake
# records do not keep competing with the handshake's crypto working set.
SHRINK_MARKER = "/* CrossInk: keep a grown input buffer until the connection is freed */"
SHRINK_ORIGINAL = """    if (!forcedFree && (usedLength > STATIC_BUFFER_LEN ||
            ssl->buffers.clearOutputBuffer.length > 0))
        return;
"""
# Validate the entire old hunk before replacing it in existing build caches.
SHRINK_LEGACY = f"""    {SHRINK_MARKER}
#if defined(FREEINK_WOLFSSL_RETAIN_INPUT_BUFFER)
    if (!forcedFree)
        return;
#else
{SHRINK_ORIGINAL}#endif
"""
SHRINK_PATCHED = f"""{SHRINK_ORIGINAL}
    {SHRINK_MARKER}
#if defined(FREEINK_WOLFSSL_RETAIN_INPUT_BUFFER)
    /* This capacity must match SecureClient::kFullRecordCapacity. Only reuse
       an empty buffer after the handshake; the original guard above protects
       pending plaintext even when all ciphertext has been consumed. */
    if (!forcedFree && usedLength == 0 &&
            ssl->options.handShakeState == HANDSHAKE_DONE &&
            ssl->buffers.inputBuffer.bufferSize == MAX_RECORD_SIZE + 256 + 64) {{
        ForceZero(ssl->buffers.inputBuffer.buffer,
            ssl->buffers.inputBuffer.length);
        ssl->buffers.inputBuffer.idx = 0;
        ssl->buffers.inputBuffer.length = 0;
        return;
    }}
#endif
"""
env.Append(CPPDEFINES=["FREEINK_WOLFSSL_RETAIN_INPUT_BUFFER", "FREEINK_WOLFSSL_RELEASE_EMPTY_INPUT_BUFFER"])


def patch_input_buffer_shrink(path: Path) -> None:
    text = path.read_text()
    if SHRINK_MARKER in text:
        if text.count(SHRINK_MARKER) == 1 and text.count(SHRINK_PATCHED) == 1:
            return
        if text.count(SHRINK_MARKER) != 1 or text.count(SHRINK_LEGACY) != 1:
            raise RuntimeError(f"Corrupt wolfSSL input buffer patch in {path}")
        text = text.replace(SHRINK_LEGACY, SHRINK_PATCHED)
    elif text.count(SHRINK_ORIGINAL) == 1:
        text = text.replace(SHRINK_ORIGINAL, SHRINK_PATCHED)
    else:
        raise RuntimeError(f"Unsupported wolfSSL ShrinkInputBuffer in {path}; refusing an unverified patch")
    path.write_text(text)
    print(f"Patched wolfSSL input buffer: {path.relative_to(PROJECT_DIR)}")


# A separate flag lets an older build disable this change even when its
# dependency cache still contains the patched source.
GROW_MARKER = "/* CrossInk: release a consumed input buffer before growing it */"
GROW_ORIGINAL = """    tmp = (byte*)XMALLOC(size + usedLength + align,
                             ssl->heap, DYNAMIC_TYPE_IN_BUFFER);
    WOLFSSL_MSG("growing input buffer");
"""
GROW_PATCHED = f"""    {GROW_MARKER}
#if defined(FREEINK_WOLFSSL_RELEASE_EMPTY_INPUT_BUFFER)
    /* No unread ciphertext or pending plaintext may refer to this buffer.
     * ShrinkInputBuffer zeroes/frees it and restores valid static-buffer state,
     * including on allocation failure below. Records that fit never get here. */
    if (ssl->buffers.inputBuffer.dynamicFlag && usedLength == 0 &&
            ssl->buffers.inputBuffer.length == ssl->buffers.inputBuffer.idx &&
            ssl->buffers.clearOutputBuffer.length == 0) {{
        ShrinkInputBuffer(ssl, FORCED_FREE);
    }}
#endif
{GROW_ORIGINAL}"""


def patch_input_buffer_growth(path: Path) -> None:
    text = path.read_text()
    if GROW_MARKER in text:
        if text.count(GROW_PATCHED) != 1 and text.count(GROW_PATCHED_WITH_RESERVE) != 1:
            raise RuntimeError(f"Corrupt wolfSSL input growth patch in {path}")
        return
    # A dependency cache patched by an earlier build of this fork already has
    # the record reserve but not this patch; compose them in place.
    reserve_only = GROW_ORIGINAL.replace(RESERVE_ALLOC_ORIGINAL, RESERVE_ALLOC_PATCHED, 1)
    if text.count(GROW_ORIGINAL) != 1 and text.count(reserve_only) == 1:
        path.write_text(text.replace(reserve_only, GROW_PATCHED_WITH_RESERVE, 1))
        print(f"Patched wolfSSL input growth: {path.relative_to(PROJECT_DIR)}")
        return
    if text.count(GROW_ORIGINAL) != 1:
        raise RuntimeError(f"Unsupported wolfSSL GrowInputBuffer in {path}; refusing an unverified patch")
    path.write_text(text.replace(GROW_ORIGINAL, GROW_PATCHED, 1))
    print(f"Patched wolfSSL input growth: {path.relative_to(PROJECT_DIR)}")


# A TLS client must buffer a whole record before decrypting it, and servers that
# ignore max_fragment_length send 16 KB records. On PSRAM-less C3 boards the
# ~16.7 KB contiguous block that needs is usually gone by the time a large OPDS
# page or book arrives, and the transfer fails with MEMORY_E (-125). Let the
# input buffer borrow the block src/network/TlsRecordReserve.cpp set aside before
# the heap fragmented, recording its full capacity so the buffer never has to
# grow again, and tell CrossInk when a server agrees to small records so the
# block can be returned. Without a reserved block the original allocation runs.
RESERVE_MARKER = "/* CrossInk: TLS record reserve */"
RESERVE_DECL_ORIGINAL = """int GrowInputBuffer(WOLFSSL* ssl, int size, int usedLength)
{
    byte* tmp;
"""
RESERVE_DECL_PATCHED = f"""{RESERVE_MARKER}
#if defined(FREEINK_TLS_RECORD_RESERVE)
void* FreeInkTlsRecordReserveTake(unsigned int want, unsigned int* capacity);
/* Referenced by TlsRecordReserve.cpp so the firmware fails to link, rather than
   silently losing the fix, if this patch was not applied. */
const int FreeInkTlsRecordReservePatched = 1;
#endif
int GrowInputBuffer(WOLFSSL* ssl, int size, int usedLength)
{{
    byte* tmp;
    unsigned int freeinkCapacity = 0;
"""
RESERVE_ALLOC_ORIGINAL = """    tmp = (byte*)XMALLOC(size + usedLength + align,
                             ssl->heap, DYNAMIC_TYPE_IN_BUFFER);
"""
RESERVE_ALLOC_PATCHED = """    tmp = NULL;
#if defined(FREEINK_TLS_RECORD_RESERVE)
    tmp = (byte*)FreeInkTlsRecordReserveTake((unsigned int)(size + usedLength + align), &freeinkCapacity);
#endif
    if (tmp == NULL) {
        freeinkCapacity = (unsigned int)(size + usedLength + align);
        tmp = (byte*)XMALLOC(size + usedLength + align,
                             ssl->heap, DYNAMIC_TYPE_IN_BUFFER);
    }
"""
RESERVE_SIZE_ORIGINAL = """    ssl->buffers.inputBuffer.buffer = tmp;
    ssl->buffers.inputBuffer.bufferSize = size + usedLength;
"""
RESERVE_SIZE_PATCHED = """    ssl->buffers.inputBuffer.buffer = tmp;
    ssl->buffers.inputBuffer.bufferSize = freeinkCapacity - align;
"""

# The growth patch above keeps the original allocation after its new block;
# the record reserve then rewrites that allocation. This is the composed form
# a fully patched source holds, which the growth patch must accept on rebuild.
assert GROW_PATCHED.count(RESERVE_ALLOC_ORIGINAL) == 1
GROW_PATCHED_WITH_RESERVE = GROW_PATCHED.replace(RESERVE_ALLOC_ORIGINAL, RESERVE_ALLOC_PATCHED, 1)

MFL_MARKER = "/* CrossInk: report accepted max_fragment_length */"
MFL_ORIGINAL = """    if (ssl->session != NULL) {
        ssl->session->mfl = *input;
    }
"""
MFL_PATCHED = f"""    if (ssl->session != NULL) {{
        ssl->session->mfl = *input;
    }}
    {MFL_MARKER}
#if defined(FREEINK_TLS_RECORD_RESERVE)
    if (!isRequest)
        FreeInkTlsRecordReserveSmallRecords(ssl->max_fragment);
#endif
"""
MFL_DECL_ORIGINAL = """static int TLSX_MFL_Parse(WOLFSSL* ssl, const byte* input, word16 length,
                          byte isRequest)
"""
MFL_DECL_PATCHED = """#if defined(FREEINK_TLS_RECORD_RESERVE)
void FreeInkTlsRecordReserveSmallRecords(unsigned int maxFragment);
#endif
static int TLSX_MFL_Parse(WOLFSSL* ssl, const byte* input, word16 length,
                          byte isRequest)
"""
env.Append(CPPDEFINES=["FREEINK_TLS_RECORD_RESERVE"])


def apply_exact(text: str, original: str, patched: str, path: Path, what: str) -> str:
    if text.count(original) != 1:
        raise RuntimeError(f"Unsupported wolfSSL {what} in {path}; refusing an unverified patch")
    return text.replace(original, patched, 1)


def patch_record_reserve(path: Path) -> None:
    text = path.read_text()
    if RESERVE_MARKER in text:
        if text.count(RESERVE_ALLOC_PATCHED) != 1 or text.count(RESERVE_SIZE_PATCHED) != 1:
            raise RuntimeError(f"Corrupt wolfSSL record reserve patch in {path}")
        return
    text = apply_exact(text, RESERVE_DECL_ORIGINAL, RESERVE_DECL_PATCHED, path, "GrowInputBuffer")
    text = apply_exact(text, RESERVE_ALLOC_ORIGINAL, RESERVE_ALLOC_PATCHED, path, "input buffer allocation")
    text = apply_exact(text, RESERVE_SIZE_ORIGINAL, RESERVE_SIZE_PATCHED, path, "input buffer size")
    path.write_text(text)
    print(f"Patched wolfSSL record reserve: {path.relative_to(PROJECT_DIR)}")


def patch_mfl_report(path: Path) -> None:
    text = path.read_text()
    if MFL_MARKER in text:
        if text.count(MFL_PATCHED) != 1:
            raise RuntimeError(f"Corrupt wolfSSL max_fragment_length patch in {path}")
        return
    text = apply_exact(text, MFL_DECL_ORIGINAL, MFL_DECL_PATCHED, path, "TLSX_MFL_Parse")
    text = apply_exact(text, MFL_ORIGINAL, MFL_PATCHED, path, "max_fragment_length parse")
    path.write_text(text)
    print(f"Patched wolfSSL max_fragment_length report: {path.relative_to(PROJECT_DIR)}")


for settings in PROJECT_DIR.glob(".pio/libdeps/*/Arduino-wolfSSL/src/user_settings.h"):
    patch_user_settings(settings)

# Order matters: the record reserve rewrites the allocation that the growth
# patch leaves in place (see GROW_PATCHED_WITH_RESERVE).
for internal in PROJECT_DIR.glob(".pio/libdeps/*/Arduino-wolfSSL/src/src/internal.c"):
    patch_input_buffer_shrink(internal)
    patch_input_buffer_growth(internal)
    patch_record_reserve(internal)

for tls in PROJECT_DIR.glob(".pio/libdeps/*/Arduino-wolfSSL/src/src/tls.c"):
    patch_mfl_report(tls)


# SP RSA public operations accept exponents up to 64 bits. Return the existing
# fallback signal for wider exponents instead of letting SP reject a key that
# general math previously supported. Keep the patch inert in older builds that
# reuse this dependency cache without the accompanying define.
RSA_MARKER = "/* CrossInk: preserve general RSA for wide public exponents */"
RSA_ORIGINAL = """    ret = RsaFunction_SP(in, inLen, out, outLen, type, key, rng);
"""
RSA_PATCHED = f"""    {RSA_MARKER}
#if defined(FREEINK_WOLFSSL_SP_RSA_FALLBACK) && !defined(WOLFSSL_SP_MATH)
    if ((type == RSA_PUBLIC_ENCRYPT || type == RSA_PUBLIC_DECRYPT) &&
            mp_count_bits(&key->e) > 64)
        ret = WC_KEY_SIZE_E;
    else
#endif
{RSA_ORIGINAL}"""
env.Append(CPPDEFINES=["FREEINK_WOLFSSL_SP_RSA_FALLBACK"])


def patch_rsa_fallback(path: Path) -> None:
    text = path.read_text()
    if RSA_MARKER in text:
        if text.count(RSA_PATCHED) != 1:
            raise RuntimeError(f"Corrupt wolfSSL RSA fallback patch in {path}")
        return
    if text.count(RSA_ORIGINAL) != 1:
        raise RuntimeError(f"Unsupported wolfSSL RSA dispatch in {path}; refusing an unverified patch")
    path.write_text(text.replace(RSA_ORIGINAL, RSA_PATCHED, 1))
    print(f"Patched wolfSSL RSA fallback: {path.relative_to(PROJECT_DIR)}")


for rsa in PROJECT_DIR.glob(".pio/libdeps/*/Arduino-wolfSSL/src/wolfcrypt/src/rsa.c"):
    patch_rsa_fallback(rsa)
