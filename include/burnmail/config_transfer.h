#ifndef BURNMAIL_CONFIG_TRANSFER_H
#define BURNMAIL_CONFIG_TRANSFER_H

#include "burnmail/error.h"
#include "burnmail/export.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct bm_transfer_lan bm_transfer_lan_t;

typedef enum bm_transfer_lan_state {
    BM_TRANSFER_LAN_WAITING   = 0,
    BM_TRANSFER_LAN_DELIVERED = 1,
    BM_TRANSFER_LAN_EXPIRED   = 2,
    BM_TRANSFER_LAN_STOPPED   = 3
} bm_transfer_lan_state_t;

/**
 * Starts a short-lived, single-use LAN HTTP server serving an AES-256-GCM
 * encrypted config payload. The returned `burnmail://pair?v=2&...` URI carries
 * ONLY the local host(s), ephemeral port, one-time session ID, and ephemeral
 * 256-bit key (zero credentials in the QR code itself).
 *
 * The ciphertext & key are securely erased after the first successful fetch,
 * after `ttl_seconds` elapses (default 120 when 0), or upon `bm_transfer_lan_stop`.
 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_transfer_lan_start(
    const char         *payload_json,
    size_t              payload_len,
    uint32_t            ttl_seconds,
    bm_transfer_lan_t **out_handle,
    char              **out_pair_uri,
    bm_error_t        **out_error
);

/**
 * Polls the current state of an active LAN pairing server.
 * Optionally writes the remaining lifetime in seconds to `out_remaining_seconds`.
 */
BURNMAIL_API bm_transfer_lan_state_t BURNMAIL_CALL bm_transfer_lan_status(
    bm_transfer_lan_t *handle,
    uint32_t          *out_remaining_seconds
);

/**
 * Stops the LAN pairing server, closes its listening socket, wipes key &
 * ciphertext buffers, and frees the handle. Safe to call with NULL.
 */
BURNMAIL_API void BURNMAIL_CALL bm_transfer_lan_stop(bm_transfer_lan_t *handle);

/**
 * Fetches and AES-256-GCM decrypts a one-time encrypted payload from a
 * `burnmail://pair?v=2&...` URI over the local network.
 * Caller frees `*out_payload_json` with `bm_string_free`.
 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_transfer_lan_fetch(
    const char  *pair_uri,
    uint32_t     timeout_ms,
    char       **out_payload_json,
    bm_error_t **out_error
);

/**
 * Encodes a config payload into 1..N `burnmail://import?v=2&...` QR frame URIs
 * separated by `\n`.
 * - When `optional_pin` is non-empty, encrypts payload using PBKDF2-HMAC-SHA256
 *   (100,000 iterations) + AES-256-GCM (`e=1`).
 * - Automatically splits large payloads into SHA-256 checksummed chunks of at
 *   most `max_chunk_chars` (default 440 when 0) so QR codes stay crisp and zero
 *   bytes are ever dropped.
 * Caller frees `*out_frames_newline` with `bm_string_free`.
 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_transfer_offline_encode(
    const char  *payload_json,
    size_t       payload_len,
    const char  *optional_pin,
    uint32_t     max_chunk_chars,
    char       **out_frames_newline,
    bm_error_t **out_error
);

/**
 * Reassembles 1..N `burnmail://import?v=2&...` (or v=1) frame URIs separated by
 * `\n` (in any order), verifies the SHA-256 checksum across all chunks, and
 * decrypts using `optional_pin` when `e=1`.
 * Caller frees `*out_payload_json` with `bm_string_free`.
 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_transfer_offline_decode(
    const char  *frames_newline,
    const char  *optional_pin,
    char       **out_payload_json,
    bm_error_t **out_error
);

#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_CONFIG_TRANSFER_H */
