#include "port_rom.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint8_t *gPortRom = NULL;

static int normalize_rom(uint8_t *data, size_t size, gp_error *err) {
    size_t i;

    if (size == GLOVER_ROM_SIZE && data[0] == 0x80 && data[1] == 0x37 &&
        data[2] == 0x12 && data[3] == 0x40) {
        return 1;
    }
    if (size == GLOVER_ROM_SIZE && data[0] == 0x37 && data[1] == 0x80 &&
        data[2] == 0x40 && data[3] == 0x12) {
        for (i = 0; i < size; i += 2) {
            uint8_t t = data[i];
            data[i] = data[i + 1];
            data[i + 1] = t;
        }
        return 1;
    }
    if (size == GLOVER_ROM_SIZE && data[0] == 0x40 && data[1] == 0x12 &&
        data[2] == 0x37 && data[3] == 0x80) {
        for (i = 0; i < size; i += 4) {
            uint8_t t0 = data[i];
            uint8_t t1 = data[i + 1];
            data[i] = data[i + 3];
            data[i + 1] = data[i + 2];
            data[i + 2] = t1;
            data[i + 3] = t0;
        }
        return 1;
    }
    if (size != GLOVER_ROM_SIZE) {
        gp_error_set(err, "ROM is %lu bytes; expected %u (8 MiB)",
                     (unsigned long)size, (unsigned)GLOVER_ROM_SIZE);
    } else {
        gp_error_set(err,
                     "unrecognised ROM byte order (first bytes %02X %02X %02X %02X)",
                     data[0], data[1], data[2], data[3]);
    }
    return 0;
}

int gp_rom_verify(const gp_rom *rom, gp_error *err) {
    uint8_t digest[20];
    char hex[41];

    if (rom == NULL || rom->data == NULL) {
        gp_error_set(err, "no ROM loaded");
        return 0;
    }
    if (rom->size != GLOVER_ROM_SIZE) {
        gp_error_set(err, "ROM is %lu bytes; expected %u (8 MiB)",
                     (unsigned long)rom->size, (unsigned)GLOVER_ROM_SIZE);
        return 0;
    }
    if (memcmp(rom->data + 0x3B, "NGVE", 4) != 0) {
        gp_error_set(err, "not Glover (USA): cartridge id is %02X %02X %02X %02X, expected NGVE",
                     rom->data[0x3B], rom->data[0x3C], rom->data[0x3D], rom->data[0x3E]);
        return 0;
    }
    gp_sha1(rom->data, rom->size, digest);
    gp_sha1_hex(digest, hex);
    if (strcmp(hex, GLOVER_ROM_SHA1) != 0) {
        gp_error_set(err, "ROM SHA-1 %s does not match Glover (USA rev 0) %s",
                     hex, GLOVER_ROM_SHA1);
        return 0;
    }
    return 1;
}

int gp_rom_load_file(const char *path, gp_rom *rom, gp_error *err) {
    FILE *f;
    long length;
    uint8_t *data;

    if (rom == NULL || path == NULL) {
        gp_error_set(err, "invalid ROM load arguments");
        return 0;
    }
    memset(rom, 0, sizeof(*rom));
    f = fopen(path, "rb");
    if (f == NULL) {
        gp_error_set(err, "cannot open ROM '%s'", path);
        return 0;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        gp_error_set(err, "cannot seek ROM '%s'", path);
        return 0;
    }
    length = ftell(f);
    if (length < 0) {
        fclose(f);
        gp_error_set(err, "cannot determine size of ROM '%s'", path);
        return 0;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        gp_error_set(err, "cannot rewind ROM '%s'", path);
        return 0;
    }
    data = (uint8_t *)malloc((size_t)length != 0 ? (size_t)length : 1);
    if (data == NULL) {
        fclose(f);
        gp_error_set(err, "out of memory reading ROM '%s'", path);
        return 0;
    }
    if (length != 0 && fread(data, 1, (size_t)length, f) != (size_t)length) {
        fclose(f);
        free(data);
        gp_error_set(err, "short read on ROM '%s'", path);
        return 0;
    }
    fclose(f);

    if (!normalize_rom(data, (size_t)length, err)) {
        free(data);
        return 0;
    }
    rom->data = data;
    rom->size = (size_t)length;
    rom->owns_data = 1;
    snprintf(rom->path, sizeof(rom->path), "%s", path);
    if (!gp_rom_verify(rom, err)) {
        gp_rom_close(rom);
        return 0;
    }
    gPortRom = rom->data;
    return 1;
}

int gp_rom_load_memory(gp_span bytes, gp_rom *rom, gp_error *err) {
    uint8_t *data;

    if (rom == NULL) {
        gp_error_set(err, "invalid ROM load arguments");
        return 0;
    }
    memset(rom, 0, sizeof(*rom));
    if (bytes.data == NULL || bytes.size == 0) {
        gp_error_set(err, "empty ROM image");
        return 0;
    }
    data = (uint8_t *)malloc(bytes.size);
    if (data == NULL) {
        gp_error_set(err, "out of memory copying ROM image");
        return 0;
    }
    memcpy(data, bytes.data, bytes.size);
    if (!normalize_rom(data, bytes.size, err)) {
        free(data);
        return 0;
    }
    rom->data = data;
    rom->size = bytes.size;
    rom->owns_data = 1;
    rom->path[0] = '\0';
    if (!gp_rom_verify(rom, err)) {
        gp_rom_close(rom);
        return 0;
    }
    gPortRom = rom->data;
    return 1;
}

void gp_rom_close(gp_rom *rom) {
    if (rom == NULL) {
        return;
    }
    if (rom->owns_data && rom->data != NULL) {
        if (gPortRom == rom->data) {
            gPortRom = NULL;
        }
        free(rom->data);
    }
    memset(rom, 0, sizeof(*rom));
}

int gp_rom_span(const gp_rom *rom, uint32_t offset, uint32_t size, gp_span *out) {
    if (rom == NULL || rom->data == NULL || out == NULL) {
        return 0;
    }
    if (offset > rom->size || size > rom->size - offset) {
        return 0;
    }
    out->data = rom->data + offset;
    out->size = size;
    return 1;
}

int gp_rom_span_range(const gp_rom *rom, uint32_t start, uint32_t end, gp_span *out) {
    if (start > end) {
        return 0;
    }
    return gp_rom_span(rom, start, end - start, out);
}
