/*
 * glover_port: early native port executable.
 *
 * W1-W4 bring-up currently exposes the verified ROM asset layer.  Future
 * milestones replace this entry point with the game lifecycle while keeping
 * `--check-assets` as the asset pipeline smoke test.
 */
#include "port_assets.h"
#include "port_game.h"
#include "port_settings.h"
#include "port_paths.h"
#include "port_save.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLOVER_PORT_VERSION "0.1.0-dev"

static void print_usage(FILE *out) {
    fprintf(out,
            "glover_port %s (native x64 PC port)\n"
            "\n"
            "Usage: glover_port [--rom PATH] [--data-dir DIR] [--save-dir DIR] [--input FILE]\n"
            "                   [--host-input|--xinput] [--config FILE] [--mute]\n"
            "                   [--right-stick-camera|--no-right-stick-camera]\n"
            "                   [--interpolate | --fps HZ | --no-interpolate]\n"
            "                   [--window-size WxH]\n"
            "                   [--check-assets | --list-assets | --print-paths |\n"
            "                    --game [--window] [--frames N] [--level N] [--screenshot FILE]]\n"
            "\n"
            "With no action, --check-assets is used.  --game boots the native game; add\n"
            "--window (alias --playable/--interactive) to open the SDL3 window and play in\n"
            "real time (60 Hz VI clock; game logic at the ROM's 30 Hz front-end / 20 Hz level\n"
            "rates, keyboard and Xbox/XInput gamepads enabled).\n"
            "--interpolate renders at the window's display refresh; --fps HZ overrides it.\n"
            "Without --window the same loop runs headlessly: --frames N (default 60) front-end\n"
            "ticks, or --level N starts level 0..47 directly.  In windowed mode --frames N exits\n"
            "after N frames and omitting --frames (or 0) runs until the window is closed or Esc\n"
            "is pressed; F11 toggles fullscreen.  --screenshot FILE captures the final rendered\n"
            "frame (24-bit BMP, or P6 PPM for a .ppm suffix); with --game and no --window it\n"
            "also enables the offscreen renderer.  --data-dir DIR overrides the user-data root\n"
            "(default: platform user data dir or $GLOVER_DATA_DIR); debug logs/files and\n"
            "default config/saves live beneath it.  --input FILE (alias --play) drives\n"
            "controller port 0 from a scripted input stream (demotest VI-duration or frame-\n"
            "indexed .frames streams).  --host-input (aliases --sdl-input/--xinput/--gamepad)\n"
            "enables the SDL3 keyboard/gamepad backend in headless runs; --config FILE selects\n"
            "config.ini (default: beside glover.sav in the save directory, or $GLOVER_CONFIG;\n"
            "a legacy <user-data>/config.ini is migrated on first load).  The gamepad right stick\n"
            "drives an analog free-look camera by default (config.ini right_stick_camera,\n"
            "right_stick_camera_invert_y; --right-stick-camera/--no-right-stick-camera override);\n"
            "it never moves scripted cameras (cutscenes, fixed shots, glides).\n"
            "Options > ENHANCEMENTS in-game has Display (interpolation, filters, CRT, widescreen,\n"
            "vsync, MSAA), Camera (FOV/auto-turn/invert/sensitivity), Controls (live keyboard and\n"
            "gamepad rebinding, dead zone, movement sensitivity), Audio (master volume/mute) and\n"
            "System (fullscreen mode, real display resolutions, monitor, render resolution,\n"
            "restore defaults); settings apply live and persist in config.ini.  --mute generates audio\n"
            "without opening the playback device.  --save-dir DIR selects the GVR8 EEPROM\n"
            "save directory (default: <user-data>/saves or $GLOVER_SAVE_DIR); config.ini lives\n"
            "there too unless --config/$GLOVER_CONFIG selects another file.  The ROM\n"
            "defaults to $GLOVER_ROM, then ./baserom.us.z64, then ./baserom.z64.  --print-paths\n"
            "shows the resolved data/save/config/log locations.  Crashes are logged with those\n"
            "paths to <user-data>/debug/crash.log and stderr.  The port never writes or derives\n"
            "copyrighted data into the tree.\n",
            GLOVER_PORT_VERSION);
}
static int list_assets(void) {
    size_t count = 0;
    const gp_asset_entry *entries = gp_asset_catalog(&count);
    size_t i;

    printf("ROM asset catalog: %lu entries\n", (unsigned long)count);
    for (i = 0; i < count; i++) {
        const gp_asset_entry *e = &entries[i];
        printf("  0x%06X..0x%06X  %-9s  id=%-3d  %s\n", e->start, e->end,
               gp_asset_kind_name(e->kind), e->id, e->name);
    }
    return 0;
}

static int check_assets(const char *rom_path, int verbose) {
    gp_rom rom;
    gp_error err;
    gp_texture_set textures;
    int textures_ready = 0;
    int ok = 0;
    size_t count = 0;
    const gp_asset_entry *entries;
    size_t i;

    size_t tex_banks = 0;
    size_t tex_total = 0;
    size_t tex_formats[4] = {0, 0, 0, 0};
    size_t tex_cycling = 0;

    size_t obj_banks = 0;
    size_t objects = 0;
    size_t nodes = 0;
    size_t anims = 0;
    size_t display_lists = 0;
    size_t dl_commands = 0;
    size_t dl_opcodes[256];
    size_t faces = 0;
    size_t vertices = 0;
    size_t texture_refs = 0;
    size_t unresolved = 0;
    size_t specific_words = 0;

    size_t landscapes = 0;
    size_t landscape_bytes = 0;
    size_t landscape_largest = 0;

    size_t audio_banks = 0;
    size_t waves = 0;
    size_t loops = 0;
    size_t book_coeffs = 0;

    size_t songs = 0;
    size_t song_tracks = 0;
    size_t song_active_tracks = 0;

    size_t demo_records = 0;
    size_t demo_words = 0;

    err.message[0] = '\0';
    memset(dl_opcodes, 0, sizeof(dl_opcodes));
    memset(&textures, 0, sizeof(textures));

    if (!gp_rom_load_file(rom_path, &rom, &err)) {
        fprintf(stderr, "glover_port: error: %s\n", err.message);
        return 1;
    }
    if (!gp_asset_addrs_selftest()) {
        fprintf(stderr, "glover_port: error: generated D_B0xxxxxx address table is inconsistent\n");
        gp_rom_close(&rom);
        return 1;
    }
    printf("ROM: %s (%lu bytes, NGVE, SHA-1 ok)\n", rom_path,
           (unsigned long)rom.size);

    entries = gp_asset_catalog(&count);
    if (!gp_texture_set_init(&textures, 20, &err)) {
        fprintf(stderr, "glover_port: error: %s\n", err.message);
        goto cleanup;
    }
    textures_ready = 1;

    /* Texture banks: load all, build the texFind-style resolver set. */
    for (i = 0; i < count; i++) {
        const gp_asset_entry *e = &entries[i];
        gp_texture_bank bank;
        size_t t;
        if (e->kind != GP_ASSET_TEXBANK) {
            continue;
        }
        if (!gp_texture_bank_load(&rom, e, &bank, &err)) {
            fprintf(stderr, "glover_port: error: %s\n", err.message);
            goto cleanup;
        }
        for (t = 0; t < bank.count; t++) {
            gp_texture *tex = &bank.textures[t];
            tex_formats[gp_texture_kind_of(tex)]++;
            if (tex->flags & GP_TEX_FLAG_PAL_ANIM) {
                tex_cycling++;
            }
        }
        tex_total += bank.count;
        tex_banks++;
        if (verbose) {
            printf("  texture bank %-26s id=%-2d %5lu textures\n", e->name, e->id,
                   (unsigned long)bank.count);
        }
        if (!gp_texture_set_add(&textures, &bank, &err)) {
            gp_texture_bank_free(&bank);
            fprintf(stderr, "glover_port: error: %s\n", err.message);
            goto cleanup;
        }
    }

    /* Object banks: parse and relocate, resolving textures through the set. */
    for (i = 0; i < count; i++) {
        const gp_asset_entry *e = &entries[i];
        gp_obj_bank bank;
        gp_texture_resolver resolver;
        size_t n;
        gp_obj_special_words *s;
        if (e->kind != GP_ASSET_OBJBANK) {
            continue;
        }
        resolver.set = &textures;
        if (!gp_obj_bank_load(&rom, e, gp_texture_resolver_fn, &resolver, &bank, &err)) {
            fprintf(stderr, "glover_port: error: %s\n", err.message);
            goto cleanup;
        }
        obj_banks++;
        objects += bank.count;
        nodes += bank.node_count;
        anims += bank.anim_count;
        texture_refs += bank.texture_references;
        unresolved += bank.unresolved_textures;
        s = &bank.special;
        specific_words += (s->gball_tex != NULL) + (s->gball_pal != NULL) +
                          (s->cball_tex != NULL) + (s->cball_pal != NULL) +
                          (s->shin_tex[0] != NULL) + (s->shin_pal[0] != NULL) +
                          (s->shin_tex[1] != NULL) + (s->shin_pal[1] != NULL) +
                          (s->gbl_bt_tex != NULL) + (s->gbl_bt_pal != NULL);
        for (n = 0; n < bank.node_count; n++) {
            gp_node *node = bank.nodes[n];
            size_t k;
            if (node->mesh != NULL) {
                if (node->mesh->face_count > 0) {
                    faces += (size_t)node->mesh->face_count;
                }
                if (node->mesh->vertex_count > 0) {
                    vertices += (size_t)node->mesh->vertex_count;
                }
            }
            if (node->dl != NULL) {
                display_lists++;
                dl_commands += node->dl_count;
                for (k = 0; k < node->dl_count; k++) {
                    uint8_t op = (uint8_t)(node->dl[k].w0 >> 24);
                    dl_opcodes[op]++;
                }
            }
        }
        if (verbose || bank.unresolved_textures != 0) {
            printf("  object bank  %-26s id=%-2d %4lu objects, %4lu nodes, %4lu anims, %lu unresolved (first %08X)\n",
                   e->name, e->id, (unsigned long)bank.count,
                   (unsigned long)bank.node_count, (unsigned long)bank.anim_count,
                   (unsigned long)bank.unresolved_textures,
                   (unsigned)bank.first_unresolved_texture);
        }
        gp_obj_bank_free(&bank);
    }

    /* Landscapes (48 size-prefixed scripts). */
    {
        gp_landscape_record *records = NULL;
        size_t n = 0;
        if (!gp_landscape_table_load(&rom, &records, &n, &err)) {
            fprintf(stderr, "glover_port: error: %s\n", err.message);
            goto cleanup;
        }
        landscapes = n;
        for (i = 0; i < n; i++) {
            landscape_bytes += records[i].script.size;
            if (records[i].script.size > landscape_largest) {
                landscape_largest = records[i].script.size;
            }
            if (records[i].name[0] == '\0') {
                fprintf(stderr, "glover_port: error: landscape %lu has an empty name\n",
                        (unsigned long)i);
                gp_landscape_table_free(records);
                goto cleanup;
            }
        }
        if (verbose) {
            printf("  landscapes: %lu records, first=%s last=%s\n", (unsigned long)n,
                   n > 0 ? records[0].name : "-", n > 0 ? records[n - 1].name : "-");
        }
        gp_landscape_table_free(records);
    }

    /* Audio pointer tables + wave banks: music and sfx. */
    {
        static const char *const ptr_names[2] = {"music_ptr", "sfx_ptr"};
        static const char *const wbk_names[2] = {"music_wbk", "sfx_wbk"};
        size_t pair;
        for (pair = 0; pair < 2; pair++) {
            const gp_asset_entry *ptr_e = gp_asset_find_named(GP_ASSET_AUDIO_PTR, ptr_names[pair]);
            const gp_asset_entry *wbk_e = gp_asset_find_named(GP_ASSET_AUDIO_WBK, wbk_names[pair]);
            gp_audio_bank bank;
            size_t w;
            if (ptr_e == NULL || wbk_e == NULL) {
                fprintf(stderr, "glover_port: error: audio bank pair %s is missing from catalog\n",
                        ptr_names[pair]);
                goto cleanup;
            }
            if (!gp_audio_bank_load(&rom, ptr_e, wbk_e, &bank, &err)) {
                fprintf(stderr, "glover_port: error: %s\n", err.message);
                goto cleanup;
            }
            audio_banks++;
            waves += bank.wave_count;
            for (w = 0; w < bank.wave_count; w++) {
                if (bank.waves[w].has_loop) {
                    loops++;
                }
                book_coeffs += bank.waves[w].book.coeff_count;
            }
            if (verbose) {
                printf("  audio bank   %-10s wavebank='%s' %4lu waves\n",
                       ptr_e->name, bank.wave_bank_name, (unsigned long)bank.wave_count);
            }
            gp_audio_bank_free(&bank);
        }
    }

    /* Songs (60 SeqSong files). */
    for (i = 0; i < count; i++) {
        const gp_asset_entry *e = &entries[i];
        gp_song song;
        if (e->kind != GP_ASSET_SONG) {
            continue;
        }
        if (!gp_song_parse(&rom, e, &song, &err)) {
            fprintf(stderr, "glover_port: error: %s\n", err.message);
            goto cleanup;
        }
        songs++;
        song_tracks += (size_t)song.num_tracks;
        song_active_tracks += song.nonzero_tracks;
        gp_song_free(&song);
    }

    /* Recorded-pad demos. */
    {
        gp_demo_record *records = NULL;
        size_t n = 0;
        if (!gp_demo_table_load(&rom, &records, &n, &err)) {
            fprintf(stderr, "glover_port: error: %s\n", err.message);
            goto cleanup;
        }
        demo_records = n;
        for (i = 0; i < n; i++) {
            demo_words += records[i].word_count;
        }
        gp_demo_table_free(records, n);
    }

#define CHECK_COUNT(label, got, want)                                               \
    do {                                                                            \
        if ((got) != (want)) {                                                      \
            fprintf(stderr, "glover_port: error: %s: got %lu, expected %lu\n",      \
                    (label), (unsigned long)(got), (unsigned long)(want));          \
            goto cleanup;                                                           \
        }                                                                           \
    } while (0)

    CHECK_COUNT("texture banks", tex_banks, 20);
    CHECK_COUNT("textures", tex_total, 1682);
    CHECK_COUNT("CI4 textures", tex_formats[GP_TEX_KIND_CI4], 1075);
    CHECK_COUNT("CI8 textures", tex_formats[GP_TEX_KIND_CI8], 68);
    CHECK_COUNT("RGBA16 textures", tex_formats[GP_TEX_KIND_RGBA16], 503);
    CHECK_COUNT("IA16 textures", tex_formats[GP_TEX_KIND_IA16], 36);
    CHECK_COUNT("palette-cycling textures", tex_cycling, 17);

    CHECK_COUNT("object banks", obj_banks, 56);
    CHECK_COUNT("objects", objects, 2090);
    CHECK_COUNT("nodes", nodes, 2922);
    CHECK_COUNT("animation templates", anims, 2090);
    CHECK_COUNT("display lists", display_lists, 2762);
    CHECK_COUNT("display-list commands", dl_commands, 195238);
    CHECK_COUNT("mesh faces", faces, 53409);
    CHECK_COUNT("mesh vertices", vertices, 39533);
    CHECK_COUNT("texture references", texture_refs, 11114);
    CHECK_COUNT("unresolved textures", unresolved, 0);
    CHECK_COUNT("special texture words", specific_words, 16);
    CHECK_COUNT("landscapes", landscapes, 48);
    CHECK_COUNT("landscape payload bytes", landscape_bytes, 275152);
    CHECK_COUNT("audio banks", audio_banks, 2);
    CHECK_COUNT("waves", waves, 321);
    CHECK_COUNT("loops", loops, 95);
    CHECK_COUNT("ADPCM book coefficients", book_coeffs, 20544);
    CHECK_COUNT("songs", songs, 60);
    CHECK_COUNT("song tracks", song_tracks, 1440);
    CHECK_COUNT("active song tracks", song_active_tracks, 515);
    CHECK_COUNT("demo records", demo_records, 44);
    CHECK_COUNT("demo s16 words", demo_words, 4296);

    /* Every one of the 17 asset display-list opcodes must have been seen. */
    {
        static const uint8_t all_ops[] = {
            GP_GFX_VTX, GP_GFX_TRI2, GP_GFX_MODIFYVTX, GP_GFX_CLEARGEOMETRYMODE,
            GP_GFX_SETGEOMETRYMODE, GP_GFX_ENDDL, GP_GFX_SETOTHERMODE_H,
            GP_GFX_CULLDL, GP_GFX_TRI1, GP_GFX_RDPLOADSYNC, GP_GFX_RDPPIPESYNC,
            GP_GFX_RDPTILESYNC, GP_GFX_LOADTLUT, GP_GFX_SETTILESIZE,
            GP_GFX_LOADBLOCK, GP_GFX_SETTILE, GP_GFX_SETTIMG
        };
        size_t op_i;
        for (op_i = 0; op_i < sizeof(all_ops) / sizeof(all_ops[0]); op_i++) {
            if (dl_opcodes[all_ops[op_i]] == 0) {
                fprintf(stderr, "glover_port: error: display-list opcode %s (0x%02X) not seen\n",
                        gp_obj_opcode_name(all_ops[op_i]), all_ops[op_i]);
                goto cleanup;
            }
        }
    }

#undef CHECK_COUNT

    printf("Textures:   %lu banks, %lu textures (CI4 %lu, CI8 %lu, RGBA16 %lu, IA16 %lu), %lu palette-cycling\n",
           (unsigned long)tex_banks, (unsigned long)tex_total,
           (unsigned long)tex_formats[GP_TEX_KIND_CI4],
           (unsigned long)tex_formats[GP_TEX_KIND_CI8],
           (unsigned long)tex_formats[GP_TEX_KIND_RGBA16],
           (unsigned long)tex_formats[GP_TEX_KIND_IA16],
           (unsigned long)tex_cycling);
    printf("Objects:    %lu banks, %lu objects, %lu nodes, %lu animation templates\n",
           (unsigned long)obj_banks, (unsigned long)objects, (unsigned long)nodes,
           (unsigned long)anims);
    printf("Geometry:   %lu display lists, %lu native commands, %lu faces, %lu vertices\n",
           (unsigned long)display_lists, (unsigned long)dl_commands,
           (unsigned long)faces, (unsigned long)vertices);
    printf("Texture keys: %lu references, %lu resolved, %lu special swap words\n",
           (unsigned long)texture_refs, (unsigned long)(texture_refs - unresolved),
           (unsigned long)specific_words);
    printf("Landscapes: %lu records, %lu payload bytes (largest %lu)\n",
           (unsigned long)landscapes, (unsigned long)landscape_bytes,
           (unsigned long)landscape_largest);
    printf("Audio:      %lu banks, %lu waves, %lu loops, %lu book coefficients\n",
           (unsigned long)audio_banks, (unsigned long)waves, (unsigned long)loops,
           (unsigned long)book_coeffs);
    printf("Songs:      %lu songs, %lu tracks (%lu active)\n",
           (unsigned long)songs, (unsigned long)song_tracks,
           (unsigned long)song_active_tracks);
    printf("Demos:      %lu records, %lu native s16 words\n",
           (unsigned long)demo_records, (unsigned long)demo_words);
    printf("ASSETS OK: all %lu catalog entries loaded from the ROM into native records\n",
           (unsigned long)count);
    ok = 1;

cleanup:
    if (textures_ready) {
        gp_texture_set_free(&textures);
    }
    gp_rom_close(&rom);
    return ok ? 0 : 1;
}

int main(int argc, char **argv) {
    const char *rom_path = NULL;
    const char *data_dir = NULL;
    const char *save_dir = NULL;
    const char *input_path = NULL;
    const char *config_path = NULL;
    const char *screenshot_path = NULL;
    const char *env_rom = getenv("GLOVER_ROM");
    int host_input = 0;
    int right_stick_camera = -1;
    int presentation_hz = PORT_PRESENTATION_AUTO;
    int want_check = 0;
    int want_list = 0;
    int want_game = 0;
    int want_paths = 0;
    int windowed = 0;
    int mute = 0;
    int frames = -1;
    int level = -1;
    int window_width = 0;
    int window_height = 0;
    int verbose = 0;
    int i;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            print_usage(stdout);
            return 0;
        } else if (strcmp(arg, "--version") == 0) {
            printf("glover_port %s\n", GLOVER_PORT_VERSION);
            return 0;
        } else if (strcmp(arg, "--rom") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "glover_port: error: --rom needs a path\n");
                return 2;
            }
            rom_path = argv[++i];
        } else if (strncmp(arg, "--rom=", 6) == 0) {
            rom_path = arg + 6;
        } else if (strcmp(arg, "--data-dir") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "glover_port: error: --data-dir needs a path\n");
                return 2;
            }
            data_dir = argv[++i];
        } else if (strncmp(arg, "--data-dir=", 11) == 0) {
            data_dir = arg + 11;
        } else if (strcmp(arg, "--save-dir") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "glover_port: error: --save-dir needs a path\n");
                return 2;
            }
            save_dir = argv[++i];
        } else if (strncmp(arg, "--save-dir=", 11) == 0) {
            save_dir = arg + 11;
        } else if (strcmp(arg, "--input") == 0 || strcmp(arg, "--play") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "glover_port: error: --input needs a file\n");
                return 2;
            }
            input_path = argv[++i];
        } else if (strncmp(arg, "--input=", 8) == 0) {
            input_path = arg + 8;
        } else if (strncmp(arg, "--play=", 7) == 0) {
            input_path = arg + 7;
        } else if (strcmp(arg, "--right-stick-camera") == 0) {
            right_stick_camera = 1;
        } else if (strcmp(arg, "--no-right-stick-camera") == 0) {
            right_stick_camera = 0;
        } else if (strcmp(arg, "--interpolate") == 0) {
            presentation_hz = -1;
        } else if (strcmp(arg, "--no-interpolate") == 0) {
            presentation_hz = 0;
        } else if (strcmp(arg, "--fps") == 0 || strncmp(arg, "--fps=", 6) == 0) {
            const char *value = arg[5] == '=' ? arg + 6 : (++i < argc ? argv[i] : "");
            char *end;
            long rate = strtol(value, &end, 10);
            if (*end || rate < 1 || rate > 1000) {
                fprintf(stderr, "glover_port: error: --fps needs a rate from 1 to 1000\n");
                return 2;
            }
            presentation_hz = (int)rate;
        } else if (strcmp(arg, "--mute") == 0) {
            mute = 1;
        } else if (strcmp(arg, "--host-input") == 0 || strcmp(arg, "--sdl-input") == 0 ||
                   strcmp(arg, "--xinput") == 0 || strcmp(arg, "--gamepad") == 0) {
            host_input = 1;
        } else if (strcmp(arg, "--window") == 0 || strcmp(arg, "--interactive") == 0 ||
                   strcmp(arg, "--playable") == 0 || strcmp(arg, "--windowed") == 0) {
            windowed = 1;
        } else if (strcmp(arg, "--headless") == 0) {
            windowed = 0;
        } else if (strcmp(arg, "--window-size") == 0 ||
                   strncmp(arg, "--window-size=", 14) == 0) {
            const char *value = arg[13] == '=' ? arg + 14
                : (++i < argc ? argv[i] : "");
            int w = 0, h = 0;
            if (sscanf(value, "%dx%d", &w, &h) != 2 ||
                w < 320 || w > 8192 || h < 240 || h > 8192) {
                fprintf(stderr,
                        "glover_port: error: --window-size needs WxH (320x240..8192x8192)\n");
                return 2;
            }
            window_width = w;
            window_height = h;
        } else if (strcmp(arg, "--screenshot") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "glover_port: error: --screenshot needs a path\n");
                return 2;
            }
            screenshot_path = argv[++i];
        } else if (strncmp(arg, "--screenshot=", 13) == 0) {
            screenshot_path = arg + 13;
        } else if (strcmp(arg, "--config") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "glover_port: error: --config needs a file\n");
                return 2;
            }
            config_path = argv[++i];
        } else if (strncmp(arg, "--config=", 9) == 0) {
            config_path = arg + 9;
        } else if (strcmp(arg, "--check-assets") == 0 || strcmp(arg, "assets") == 0) {
            want_check = 1;
        } else if (strcmp(arg, "--list-assets") == 0 || strcmp(arg, "list") == 0) {
            want_list = 1;
        } else if (strcmp(arg, "--print-paths") == 0) {
            want_paths = 1;
        } else if (strcmp(arg, "--game") == 0 || strcmp(arg, "--run") == 0) {
            want_game = 1;
        } else if (strcmp(arg, "--frames") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "glover_port: error: --frames needs a count\n");
                return 2;
            }
            frames = atoi(argv[++i]);
            if (frames < 0) frames = 0;
        } else if (strcmp(arg, "--level") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "glover_port: error: --level needs a level number\n");
                return 2;
            }
            level = atoi(argv[++i]);
            if (level < 0 || level >= 48) {
                fprintf(stderr, "glover_port: error: --level must be 0..47\n");
                return 2;
            }
        } else if (strcmp(arg, "--verbose") == 0 || strcmp(arg, "-v") == 0) {
            verbose = 1;
        } else {
            fprintf(stderr, "glover_port: error: unknown argument '%s'\n", arg);
            print_usage(stderr);
            return 2;
        }
    }
    if ((want_check && want_list) ||
        (want_game && (want_check || want_list || want_paths)) ||
        (want_paths && (want_check || want_list))) {
        fprintf(stderr, "glover_port: error: choose one action\n");
        return 2;
    }
    if (want_paths) {
        char data_buf[1024];
        char save_buf[1024];
        char cfg_buf[1200];
        const char *env_cfg;
        if (data_dir != NULL && !portPathsSetUserDataDir(data_dir)) {
            fprintf(stderr, "glover_port: error: --data-dir path is too long\n");
            return 2;
        }
        if (save_dir != NULL && !portSaveSetDirectory(save_dir)) {
            fprintf(stderr, "glover_port: error: --save-dir path is too long\n");
            return 2;
        }
        if (!portPathsUserDataDir(data_buf, sizeof(data_buf))) {
            snprintf(data_buf, sizeof(data_buf), "(unresolved)");
        }
        if (!portSaveResolveDirectory(save_buf, sizeof(save_buf))) {
            snprintf(save_buf, sizeof(save_buf), "(unresolved)");
        }
        env_cfg = getenv("GLOVER_CONFIG");
        if (config_path != NULL && config_path[0] != '\0') {
            snprintf(cfg_buf, sizeof(cfg_buf), "%s", config_path);
        } else if (env_cfg != NULL && env_cfg[0] != '\0') {
            snprintf(cfg_buf, sizeof(cfg_buf), "%s", env_cfg);
        } else {
            snprintf(cfg_buf, sizeof(cfg_buf), "%s%cconfig.ini", save_buf,
#ifdef _WIN32
                     '\\'
#else
                     '/'
#endif
                     );
        }
        printf("user data: %s\nsaves: %s%cglover.sav\nconfig: %s\ndebug log: %s%cdebug%cglover.log\ncrash log: %s%cdebug%ccrash.log\n",
               data_buf, save_buf,
#ifdef _WIN32
               '\\',
#else
               '/',
#endif
               cfg_buf, data_buf,
#ifdef _WIN32
               '\\', '\\',
#else
               '/', '/',
#endif
               data_buf,
#ifdef _WIN32
               '\\', '\\'
#else
               '/', '/'
#endif
               );
        return 0;
    }
    if (want_list) {
        return list_assets();
    }
    (void)want_check; /* --check-assets is the default action. */
    if (rom_path == NULL || rom_path[0] == '\0') {
        rom_path = (env_rom != NULL && env_rom[0] != '\0') ? env_rom : NULL;
    }
    if (rom_path == NULL) {
        static const char *const defaults[] = {"baserom.us.z64", "baserom.z64"};
        size_t d;
        for (d = 0; d < sizeof(defaults) / sizeof(defaults[0]); d++) {
            FILE *probe = fopen(defaults[d], "rb");
            if (probe != NULL) {
                fclose(probe);
                rom_path = defaults[d];
                break;
            }
        }
    }
    if (rom_path == NULL) {
        fprintf(stderr,
                "glover_port: error: no ROM found (pass --rom PATH or set GLOVER_ROM; "
                "expected Glover USA rev 0, SHA-1 %s)\n", GLOVER_ROM_SHA1);
        return 2;
    }
    if (want_game) {
        PortGameRunOptions opts;
        if (data_dir != NULL && !portPathsSetUserDataDir(data_dir)) {
            fprintf(stderr, "glover_port: error: --data-dir path is too long\n");
            return 2;
        }
        if (save_dir != NULL && !portSaveSetDirectory(save_dir)) {
            fprintf(stderr, "glover_port: error: --save-dir path is too long\n");
            return 2;
        }
        memset(&opts, 0, sizeof(opts));
        opts.rom_path = rom_path;
        opts.input_path = input_path;
        opts.config_path = config_path;
        opts.host_input = host_input;
        opts.frames = (frames < 0) ? (windowed ? 0 : 60) : frames;
        if (!windowed && opts.frames < 1) opts.frames = 1;
        opts.level = level;
        opts.windowed = windowed;
        opts.mute = mute;
        opts.right_stick_camera = right_stick_camera;
        opts.presentation_hz = presentation_hz;
        opts.window_width = window_width;
        opts.window_height = window_height;
        opts.screenshot_path = screenshot_path;
        return portGameRun(&opts);
    }
    return check_assets(rom_path, verbose);
}
