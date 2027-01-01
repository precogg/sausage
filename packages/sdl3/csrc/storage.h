#pragma once
// Save slots on disk (ADR 0028): <root>/<profile>/<slot>.sav, the version before it in <slot>.sav.bak, and one thread that
// writes them and options.toml. A store needs no window. Use it from one thread.
#include "sdl3_shim.h"

typedef struct SgSaveStats {
    uint64_t bytes;   // written in all
    uint64_t last_us; // how long the last write took
    uint32_t written, failed;
    uint32_t replaced; // writes that a newer one for the same slot overtook
    uint32_t cleaned;  // unfinished files that opening the store found
    uint32_t waiting, writing;
} SgSaveStats;

#define SG_SAVE_NONE UINT64_MAX
enum { SG_SAVE_IDLE, SG_SAVE_PENDING, SG_SAVE_OK, SG_SAVE_FAILED };
enum { SG_COPIES_NONE, SG_COPIES_ANOTHER, SG_COPIES_UNKNOWN };

// Which folders the system uses: 0 Linux, 1 Windows, 2 macOS.
uint32_t sausage_sdl_storage_os(void);
// An environment variable in UTF-8, or the home folder when HOME or USERPROFILE is not set. Returns the length of all of it.
uint64_t sausage_sdl_storage_env(const uint8_t *name, size_t name_len, uint8_t *out, size_t out_len);

// Removes what a crash left unfinished more than a minute ago. Creates the folder and, but for Windows, an empty file `.lock` in
// it, by which copies of the game know of each other. The folder of a profile comes with its first write.
uint64_t sausage_sdl_save_open(const uint8_t *root, size_t len);
// Whether another copy of the game had the folder open when this store was opened (SG_COPIES_*), and why that is unknown.
uint32_t sausage_sdl_save_copies(uint64_t store);
uint64_t sausage_sdl_save_copies_error(uint64_t store, uint8_t *out, size_t out_len);
// Waits for the writes that are left, but not for ever: 0 when the disk did not finish in time.
uint32_t sausage_sdl_save_close(uint64_t store);
// Copies `data` and returns. 0 when it was refused, and sausage_sdl_save_error says why.
uint32_t sausage_sdl_save_write(uint64_t store, const uint8_t *profile, size_t profile_len, const uint8_t *slot, size_t slot_len, const uint8_t *data, size_t len);
uint32_t sausage_sdl_save_status(uint64_t store);
uint64_t sausage_sdl_save_error(uint64_t store, uint8_t *out, size_t out_len);
// These two return a length, or SG_SAVE_NONE, and sausage_sdl_save_take then gives the bytes, once. A list is text with a line
// "slot bytes has_backup" for each slot, by name.
uint64_t sausage_sdl_save_read(uint64_t store, const uint8_t *profile, size_t profile_len, const uint8_t *slot, size_t slot_len, uint32_t backup, uint64_t most);
uint64_t sausage_sdl_save_list(uint64_t store, const uint8_t *profile, size_t profile_len);
void sausage_sdl_save_take(uint64_t store, uint8_t *out, size_t out_len);
// Also the backup, and writes for the slot that wait. 0 when there was nothing.
uint32_t sausage_sdl_save_delete(uint64_t store, const uint8_t *profile, size_t profile_len, const uint8_t *slot, size_t slot_len);
// Copies the text, and returns. The thread writes it to options.toml in `folder`, which it makes. 0 when it was refused. The
// status is that of the last one (SG_SAVE_*), and told once when it has ended. SG_SAVE_FAILED leaves why in `out`, and its length
// in `len`. How saves go is not touched by it, but sausage_sdl_save_close waits for both.
uint32_t sausage_sdl_options_write(uint64_t store, const uint8_t *folder, size_t folder_len, const uint8_t *text, size_t len);
uint32_t sausage_sdl_options_status(uint64_t store, uint8_t *out, size_t out_len, uint64_t *len, size_t len_count);
void sausage_sdl_save_stats(uint64_t store, SgSaveStats *out, size_t out_len);
// For tests: a disk that takes its time. Writes wait until this is off.
void sausage_sdl_save_hold(uint64_t store, uint32_t on);
