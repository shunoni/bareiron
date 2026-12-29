#include "globals.h"

#ifdef SYNC_WORLD_TO_DISK

#include <stdio.h>

#ifdef SYNC_WORLD_TO_SD_CARD
  #include "driver/gpio.h"
  #include "driver/sdspi_host.h"
  #include "driver/spi_common.h"
  #include "esp_vfs_fat.h"
  #include "sdmmc_cmd.h"
  #define FILE_PATH "/sd/world.bin"
#elif defined(ESP_PLATFORM)
  #include "esp_littlefs.h"
  #define FILE_PATH "/littlefs/world.bin"
#else
  #define FILE_PATH "world.bin"
#endif

#include "tools.h"
#include "registries.h"
#include "serialize.h"

int64_t last_disk_sync_time = 0;
// Whether there's a world file to write to
uint8_t disk_ready = false;

#ifdef SYNC_WORLD_TO_SD_CARD
// Mounts the SD card, returns non-zero on failure
static int mountCard () {

  spi_bus_config_t bus = {
    .mosi_io_num = SD_PIN_MOSI,
    .miso_io_num = SD_PIN_MISO,
    .sclk_io_num = SD_PIN_SCK,
    .quadwp_io_num = -1,
    .quadhd_io_num = -1,
    .max_transfer_sz = 4096
  };
  if (spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO) != ESP_OK) return 1;
  gpio_set_pull_mode(SD_PIN_MISO, GPIO_PULLUP_ONLY);

  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = SPI2_HOST;
  // Slower than what cards can do, for the sake of long jumper wires
  host.max_freq_khz = 10000;

  sdspi_device_config_t device = SDSPI_DEVICE_CONFIG_DEFAULT();
  device.gpio_cs = SD_PIN_CS;
  device.host_id = SPI2_HOST;

  // Never format the card, there might be other things on it
  esp_vfs_fat_sdmmc_mount_config_t mount = {
    .format_if_mount_failed = false,
    .max_files = 1
  };

  sdmmc_card_t *card;
  esp_err_t ret = esp_vfs_fat_sdspi_mount("/sd", &host, &device, &mount, &card);
  if (ret != ESP_OK) {
    printf("SD card error 0x%x\n", ret);
    spi_bus_free(SPI2_HOST);
    return 1;
  }
  return 0;
}
#endif

// Restores world data from disk, or writes world file if it doesn't exist
int initSerializer () {

  last_disk_sync_time = get_program_time();

  #ifdef SYNC_WORLD_TO_SD_CARD
    if (mountCard()) {
      printf("WARNING: No usable SD card, the world will NOT be saved!\n\n");
      return 0;
    }
  #elif defined(ESP_PLATFORM)
    esp_vfs_littlefs_conf_t conf = {
      .base_path = "/littlefs",
      .partition_label = "littlefs",
      .format_if_mount_failed = true,
      .dont_mount = false
    };

    esp_err_t ret = esp_vfs_littlefs_register(&conf);
    if (ret != ESP_OK) {
      printf("LittleFS error %d\n", ret);
      perror("Failed to mount LittleFS. Aborting.");
      return 1;
    }
  #endif

  // Attempt to open existing world file
  FILE *file = fopen(FILE_PATH, "rb");
  if (file) {

    // A different size means different settings (or a cut off file), in which
    // case player data would be read from the wrong place
    fseek(file, 0, SEEK_END);
    long size = ftell(file);
    rewind(file);
    if (size != (long)(sizeof(block_changes) + sizeof(player_data))) {
      printf("\"world.bin\" is %ld bytes long, expected %ld. Was it made with a different MAX_BLOCK_CHANGES or MAX_PLAYERS? Aborting.\n", size, (long)(sizeof(block_changes) + sizeof(player_data)));
      fclose(file);
      return 1;
    }

    // Read block changes from the start of the file directly into memory
    size_t read = fread(block_changes, 1, sizeof(block_changes), file);
    if (read != sizeof(block_changes)) {
      printf("Read %u bytes from \"world.bin\", expected %u (block changes). Aborting.\n", read, sizeof(block_changes));
      fclose(file);
      return 1;
    }
    // Find the index of the last occupied entry to recover block_changes_count
    for (int i = 0; i < MAX_BLOCK_CHANGES; i ++) {
      if (block_changes[i].block == 0xFF) continue;
      if (block_changes[i].block == B_chest) i += 14;
      if (i >= block_changes_count) block_changes_count = i + 1;
    }
    // Seek past block changes to start reading player data
    if (fseek(file, sizeof(block_changes), SEEK_SET) != 0) {
      perror("Failed to seek to player data in \"world.bin\". Aborting.");
      fclose(file);
      return 1;
    }
    // Read player data directly into memory
    read = fread(player_data, 1, sizeof(player_data), file);
    fclose(file);
    if (read != sizeof(player_data)) {
      printf("Read %u bytes from \"world.bin\", expected %u (player data). Aborting.\n", read, sizeof(player_data));
      return 1;
    }

  } else { // World file doesn't exist or failed to open
    printf("No \"world.bin\" file found, creating one...\n\n");

    // Try to create the file in binary write mode
    file = fopen(FILE_PATH, "wb");
    if (!file) {
      perror(
        "Failed to open \"world.bin\" for writing.\n"
        "Consider checking permissions or disabling SYNC_WORLD_TO_DISK in \"globals.h\"."
      );
      return 1;
    }
    // Write initial block changes array
    // This should be done after all entries have had `block` set to 0xFF
    size_t written = fwrite(block_changes, 1, sizeof(block_changes), file);
    if (written != sizeof(block_changes)) {
      perror(
        "Failed to write initial block data to \"world.bin\".\n"
        "Consider checking permissions or disabling SYNC_WORLD_TO_DISK in \"globals.h\"."
      );
      fclose(file);
      return 1;
    }
    // Seek past written block changes to start writing player data
    if (fseek(file, sizeof(block_changes), SEEK_SET) != 0) {
      perror(
        "Failed to seek past block changes in \"world.bin\"."
        "Consider checking permissions or disabling SYNC_WORLD_TO_DISK in \"globals.h\"."
      );
      fclose(file);
      return 1;
    }
    // Write initial player data to disk (should be just nulls?)
    written = fwrite(player_data, 1, sizeof(player_data), file);
    fclose(file);
    if (written != sizeof(player_data)) {
      perror(
        "Failed to write initial player data to \"world.bin\".\n"
        "Consider checking permissions or disabling SYNC_WORLD_TO_DISK in \"globals.h\"."
      );
      return 1;
    }

  }

  disk_ready = true;
  return 0;
}

// Writes a range of block change entries to disk
void writeBlockChangesToDisk (int from, int to) {

  if (!disk_ready) return;
  if (to >= MAX_BLOCK_CHANGES) to = MAX_BLOCK_CHANGES - 1;
  if (from > to) return;

  // Try to open the file in rw (without overwriting)
  FILE *file = fopen(FILE_PATH, "r+b");
  if (!file) {
    perror("Failed to open \"world.bin\". Block updates have been dropped.");
    return;
  }

  // Seek to relevant offset in file
  if (fseek(file, from * sizeof(BlockChange), SEEK_SET) != 0) {
    fclose(file);
    perror("Failed to seek in \"world.bin\". Block updates have been dropped.");
    return;
  }
  // Write block change entries to file
  size_t count = to - from + 1;
  if (fwrite(&block_changes[from], sizeof(BlockChange), count, file) != count) {
    fclose(file);
    perror("Failed to write to \"world.bin\". Block updates have been dropped.");
    return;
  }

  fclose(file);
}

// Writes all player data to disk
void writePlayerDataToDisk () {

  if (!disk_ready) return;

  // Try to open the file in rw (without overwriting)
  FILE *file = fopen(FILE_PATH, "r+b");
  if (!file) {
    perror("Failed to open \"world.bin\". Player updates have been dropped.");
    return;
  }
  // Seek past block changes in file
  if (fseek(file, sizeof(block_changes), SEEK_SET) != 0) {
    fclose(file);
    perror("Failed to seek in \"world.bin\". Player updates have been dropped.");
    return;
  }
  // Write full player data array to file
  // Since this is a bigger write, it should ideally be done infrequently
  if (fwrite(&player_data, 1, sizeof(player_data), file) != sizeof(player_data)) {
    fclose(file);
    perror("Failed to write to \"world.bin\". Player updates have been dropped.");
    return;
  }

  fclose(file);
}

// Writes data queued for interval writes, but only if enough time has passed
void writeDataToDiskOnInterval () {

  // Skip this write if enough time hasn't passed since the last one
  if (get_program_time() - last_disk_sync_time < DISK_SYNC_INTERVAL) return;
  last_disk_sync_time = get_program_time();

  // Write full player data and block changes buffers
  writePlayerDataToDisk();
  #ifdef DISK_SYNC_BLOCKS_ON_INTERVAL
  writeBlockChangesToDisk(0, block_changes_count);
  #endif

}

#ifdef ALLOW_CHESTS
// Writes a chest slot change to disk
void writeChestChangesToDisk (uint8_t *storage_ptr, uint8_t slot) {
  /**
   * More chest-related memory hacks!!
   *
   * Since chests are implemented in the block_changes array, any
   * changes to the contents of a chest have to be synced to the block
   * changes part of the world file. The index of the "blocks" is
   * determined as such:
   *
   * The storage pointer points to the block entry directly following
   * the chest itself. To get the index of this entry, we can subtract
   * the pointer to the block changes array (cast to uint8_t*) from the
   * storage pointer. This gets us the amount of bytes between the start
   * of the block changes array and the chest's item data, as a pointer.
   * To get the actual block index, we cast this weird pointer to an
   * integer, and divide it by the byte size of the BlockChange struct.
   * Finally, the chest slot divided by 2 is added to this index to get
   * the block entry pertaining to the relevant chest slot, as each
   * entry encodes exactly 2 slots.
   */
  int index = (int)(storage_ptr - (uint8_t *)block_changes) / sizeof(BlockChange) + slot / 2;
  writeBlockChangesToDisk(index, index);
}
#endif

#endif
