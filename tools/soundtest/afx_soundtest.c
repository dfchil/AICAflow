/* afx_soundtest: plays a script of AICAflow calls, on the Dreamcast or on the
 * host backend, so the two can be recorded and compared sound by sound
 * (tools/soundtest/soundtest.py compare). See docs/soundtest.md.
 *
 *   Host:      afx_soundtest script.txt out.wav  -> out.wav and out.json
 *              Asset paths are relative to the script's folder.
 *   Dreamcast: reads /pc/soundtest.txt; asset paths are relative to /pc.
 *
 * A script has setup lines, run before the clock starts, then timed lines,
 * "<ms> <op> <args>", in ascending time:
 *   bank NAME FILE.afb               load a bank
 *   flow NAME FILE.afx|.afm BANK...  upload a flow or load a song on banks
 *   dsp PRESET                       install a DSP preset as the scene program
 *   MS play LABEL FLOW [GAIN]        activate a flow; a new slot named LABEL
 *   MS gain LABEL GAIN               the newest LABEL instance's gain, 0..255
 *   MS tempo LABEL Q8_8              its tempo scale (256 = as authored)
 *   MS stop LABEL                    stop it
 *   MS mark TEXT                     print TEXT (with the time on the console)
 *   MS end                           the test ends here
 * Lines starting with # and blank lines are skipped. */
#include <aicaflow/bank.h>
#include <aicaflow/dsp.h>
#include <aicaflow/host.h>
#include <aicaflow/protocol.h>
#include <aicaflow/song.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef AFX_SOUNDTEST_HOST
#include <aicaflow/host_audio.h>
#else
#include <kos.h>
static const uint8_t firmware[] = {
#embed "../../firmware/aicaflow.drv"
};
#endif

#define MAX_BANKS 16
#define MAX_FLOWS 256
#define MAX_EVENTS 4096
#define MAX_SLOTS 1024
#define MAX_FLOW_BANKS 8
#define NAME_BYTES 64

typedef struct {
  char name[NAME_BYTES];
  afx_bank_t bank;
} bank_entry_t;

typedef struct {
  char name[NAME_BYTES];
  afx_asset_t asset;
} flow_entry_t;

enum { OP_PLAY, OP_GAIN, OP_TEMPO, OP_STOP, OP_MARK, OP_END };

typedef struct {
  uint32_t ms;
  int op;
  char label[NAME_BYTES];
  char text[NAME_BYTES * 2];
  int flow;
  long value;
} event_t;

/* One play: where it started and ended, in rendered frames (host only). */
typedef struct {
  char label[NAME_BYTES];
  int flow;
  afx_instance_t instance;
  uint32_t start;
  uint32_t end;
  const char *ended_by;
} slot_t;

static bank_entry_t banks[MAX_BANKS];
static int bank_count;
static flow_entry_t flows[MAX_FLOWS];
static int flow_count;
static event_t events[MAX_EVENTS];
static int event_count;
static slot_t slots[MAX_SLOTS];
static int slot_count;
static char base[512];
static uint32_t frames_now; /* host: frames rendered so far */

static void path_join(char *out, size_t size, const char *name) {
  snprintf(out, size, "%s%s", base, name);
}

static int find_bank(const char *name) {
  for (int i = 0; i < bank_count; i++)
    if (!strcmp(banks[i].name, name)) return i;
  return -1;
}

static int find_flow(const char *name) {
  for (int i = 0; i < flow_count; i++)
    if (!strcmp(flows[i].name, name)) return i;
  return -1;
}

static int newest_slot(const char *label) {
  for (int i = slot_count - 1; i >= 0; i--)
    if (!strcmp(slots[i].label, label)) return i;
  return -1;
}

static void *read_file(const char *path, uint32_t *size) {
  FILE *file = fopen(path, "rb");
  if (!file) return NULL;
  fseek(file, 0, SEEK_END);
  long length = ftell(file);
  fseek(file, 0, SEEK_SET);
  void *data = length > 0 ? aligned_alloc(32, ((size_t)length + 31) & ~(size_t)31) : NULL;
  if (data && fread(data, 1, (size_t)length, file) != (size_t)length) {
    free(data);
    data = NULL;
  }
  fclose(file);
  *size = (uint32_t)length;
  return data;
}

static int fail(int line, const char *what) {
  fprintf(stderr, "soundtest: line %d: %s\n", line, what);
  return 1;
}

/* Setup lines run as they are read; timed lines are kept for the run. */
static int load_script(const char *path) {
  FILE *file = fopen(path, "r");
  if (!file) {
    fprintf(stderr, "soundtest: cannot read %s\n", path);
    return 1;
  }
  char line[512];
  int number = 0;
  uint32_t last_ms = 0;
  while (fgets(line, sizeof(line), file)) {
    number++;
    line[strcspn(line, "\r\n")] = '\0';
    char *words[2 + MAX_FLOW_BANKS + 2];
    int count = 0;
    for (char *w = strtok(line, " \t"); w && count < (int)(sizeof(words) / sizeof(words[0]));
         w = strtok(NULL, " \t"))
      words[count++] = w;
    if (count == 0 || words[0][0] == '#') continue;
    char full[600];
    if (!strcmp(words[0], "bank") && count == 3) {
      if (bank_count == MAX_BANKS) return fail(number, "too many banks");
      bank_entry_t *b = &banks[bank_count];
      snprintf(b->name, sizeof(b->name), "%s", words[1]);
      path_join(full, sizeof(full), words[2]);
      int result = afx_bank_load_file(&b->bank, full);
      if (result) {
        fprintf(stderr, "soundtest: bank %s: %d\n", full, result);
        return 1;
      }
      bank_count++;
    } else if (!strcmp(words[0], "flow") && count >= 3) {
      if (flow_count == MAX_FLOWS) return fail(number, "too many flows");
      const afx_bank_t *list[MAX_FLOW_BANKS];
      uint32_t listed = 0;
      for (int i = 3; i < count && listed < MAX_FLOW_BANKS; i++) {
        int b = find_bank(words[i]);
        if (b < 0) return fail(number, "unknown bank");
        list[listed++] = &banks[b].bank;
      }
      uint32_t size;
      path_join(full, sizeof(full), words[2]);
      void *data = read_file(full, &size);
      if (!data) {
        fprintf(stderr, "soundtest: cannot read %s\n", full);
        return 1;
      }
      flow_entry_t *f = &flows[flow_count];
      snprintf(f->name, sizeof(f->name), "%s", words[1]);
      int result = size >= 4 && !memcmp(data, "AFM1", 4)
                       ? afx_song_load(list, listed, data, size, &f->asset)
                       : afx_flow_upload(list, listed, data, size, &f->asset);
      free(data);
      if (result) {
        fprintf(stderr, "soundtest: flow %s: %d\n", full, result);
        return 1;
      }
      flow_count++;
    } else if (!strcmp(words[0], "dsp") && count == 2) {
      afx_dsp_program_t program;
      int result = afx_dsp_program_preset(&program, words[1]);
      if (!result) result = afx_dsp_scene_program(&program, sizeof(program));
      if (result) return fail(number, "unknown DSP preset");
    } else if (words[0][0] >= '0' && words[0][0] <= '9' && count >= 2) {
      if (event_count == MAX_EVENTS) return fail(number, "too many events");
      event_t *e = &events[event_count];
      memset(e, 0, sizeof(*e));
      e->ms = (uint32_t)strtoul(words[0], NULL, 10);
      if (e->ms < last_ms) return fail(number, "times must ascend");
      last_ms = e->ms;
      const char *op = words[1];
      if (!strcmp(op, "play") && (count == 4 || count == 5)) {
        e->op = OP_PLAY;
        e->flow = find_flow(words[3]);
        if (e->flow < 0) return fail(number, "unknown flow");
        e->value = count == 5 ? strtol(words[4], NULL, 10) : 255;
      } else if (!strcmp(op, "gain") && count == 4) {
        e->op = OP_GAIN;
        e->value = strtol(words[3], NULL, 10);
      } else if (!strcmp(op, "tempo") && count == 4) {
        e->op = OP_TEMPO;
        e->value = strtol(words[3], NULL, 10);
      } else if (!strcmp(op, "stop") && count == 3) {
        e->op = OP_STOP;
      } else if (!strcmp(op, "mark") && count >= 3) {
        e->op = OP_MARK;
        for (int i = 2; i < count; i++) {
          strncat(e->text, words[i], sizeof(e->text) - strlen(e->text) - 2);
          if (i + 1 < count) strcat(e->text, " ");
        }
      } else if (!strcmp(op, "end") && count == 2) {
        e->op = OP_END;
      } else {
        return fail(number, "unknown timed line");
      }
      if (e->op != OP_MARK && e->op != OP_END)
        snprintf(e->label, sizeof(e->label), "%s", words[2]);
      event_count++;
    } else {
      return fail(number, "unknown line");
    }
  }
  fclose(file);
  if (event_count == 0 || events[event_count - 1].op != OP_END) {
    fprintf(stderr, "soundtest: the script must end with an end line\n");
    return 1;
  }
  return 0;
}

/* Runs one timed line. A refused activation is retried by the caller. */
static int run_event(const event_t *e, uint32_t now_ms) {
  int s, result = 0;
  switch (e->op) {
  case OP_PLAY: {
    if (slot_count == MAX_SLOTS) {
      fprintf(stderr, "soundtest: %u ms: more than %d plays, %s not played\n", (unsigned)e->ms,
              MAX_SLOTS, e->label);
      return 0;
    }
    afx_instance_t instance;
    result = afx_instance_activate(flows[e->flow].asset, &instance);
    if (result) return result;
    /* As a game would: on the console the firmware may take the activation
     * a pass before the gain, so the onset can start at full gain. */
    if (e->value != 255) afx_instance_gain(instance, (uint8_t)e->value);
    slot_t *slot = &slots[slot_count];
    snprintf(slot->label, sizeof(slot->label), "%s", e->label);
    slot->flow = e->flow;
    slot->instance = instance;
    slot->start = frames_now;
    slot->end = 0;
    slot->ended_by = NULL;
    slot_count++;
    break;
  }
  case OP_GAIN:
  case OP_TEMPO:
  case OP_STOP:
    s = newest_slot(e->label);
    if (s < 0) {
      fprintf(stderr, "soundtest: %u ms: no %s playing\n", (unsigned)e->ms, e->label);
      return 0;
    }
    if (e->op == OP_GAIN) result = afx_instance_gain(slots[s].instance, (uint8_t)e->value);
    else if (e->op == OP_TEMPO) result = afx_instance_tempo(slots[s].instance, (uint16_t)e->value);
    else {
      result = afx_instance_stop(slots[s].instance);
      if (!result && slots[s].end == 0) {
        slots[s].end = frames_now;
        slots[s].ended_by = "stop";
      }
    }
    break;
  case OP_MARK:
    printf("SOUNDTEST MARK %u ms %s\n", (unsigned)now_ms, e->text);
    break;
  }
  return result;
}

#ifdef AFX_SOUNDTEST_HOST
static void put32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }

static void json_string(FILE *out, const char *s) {
  fputc('"', out);
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') fputc('\\', out);
    fputc(*s, out);
  }
  fputc('"', out);
}

/* Each open play's state, read from the AICA after every step, so the ends
 * in the JSON do not depend on when AICAflow's event thread runs. */
static void poll_ends(void) {
  for (int i = 0; i < slot_count; i++) {
    if (slots[i].end) continue;
    afx_instance_status_t status;
    int result = afx_instance_refresh(slots[i].instance);
    if (!result) result = afx_instance_status(slots[i].instance, &status);
    if (result || (status.state & AFX_STATE_MASK) == AFX_DONE ||
        (status.state & AFX_STATE_MASK) == AFX_ERROR) {
      slots[i].end = frames_now;
      slots[i].ended_by = "end";
    }
  }
}

int main(int argc, char **argv) {
  if (argc != 3) {
    fprintf(stderr, "usage: afx_soundtest script.txt out.wav\n");
    return 2;
  }
  const char *slash = strrchr(argv[1], '/');
  if (slash) snprintf(base, sizeof(base), "%.*s/", (int)(slash - argv[1]), argv[1]);
  uint32_t firmware_size;
  void *firmware = read_file(AFX_SOUNDTEST_FIRMWARE, &firmware_size);
  if (!firmware) {
    fprintf(stderr, "soundtest: cannot read %s\n", AFX_SOUNDTEST_FIRMWARE);
    return 1;
  }
  int result = afx_init(firmware, firmware_size);
  if (result) {
    fprintf(stderr, "soundtest: afx_init %d\n", result);
    return 1;
  }
  if (load_script(argv[1])) return 1;

  FILE *out = fopen(argv[2], "wb");
  if (!out) {
    fprintf(stderr, "soundtest: cannot write %s\n", argv[2]);
    return 1;
  }
  uint8_t header[44] = {0};
  fwrite(header, 1, sizeof(header), out);
  const uint32_t rate = afx_host_audio_rate();
  /* Rendered a millisecond at a time, the timed lines between them; each
   * step ends on the frame its millisecond does. */
  int16_t buffer[2 * 64];
  int next = 0;
  uint32_t ms = 0;
  long clipped = 0;
  for (;; ms++) {
    while (next < event_count && events[next].ms <= ms) {
      if (events[next].op == OP_END) break;
      result = run_event(&events[next], ms);
      if (result) {
        /* Refusals pass as the ARM7 takes commands: try again next step. */
        if (ms - events[next].ms > 1000) {
          fprintf(stderr, "soundtest: %u ms: refused (%d)\n", (unsigned)events[next].ms, result);
          next++;
        }
        break;
      }
      next++;
    }
    if (next < event_count && events[next].op == OP_END && events[next].ms <= ms) break;
    const uint32_t step = (uint32_t)((uint64_t)(ms + 1) * rate / 1000) - frames_now;
    afx_host_audio_render(buffer, step);
    for (uint32_t i = 0; i < 2 * step; i++)
      if (buffer[i] >= 32767 || buffer[i] <= -32768) clipped++;
    fwrite(buffer, 4, step, out);
    frames_now += step;
    poll_ends();
  }
  uint32_t frames = frames_now;
  memcpy(header, "RIFF", 4), put32(header + 4, 36 + frames * 4);
  memcpy(header + 8, "WAVEfmt ", 8), put32(header + 16, 16), put16(header + 20, 1);
  put16(header + 22, 2), put32(header + 24, rate), put32(header + 28, rate * 4);
  put16(header + 32, 4), put16(header + 34, 16);
  memcpy(header + 36, "data", 4), put32(header + 40, frames * 4);
  fseek(out, 0, SEEK_SET);
  fwrite(header, 1, sizeof(header), out);
  fclose(out);

  char json[600];
  snprintf(json, sizeof(json), "%.*s.json",
           (int)(strlen(argv[2]) > 4 && !strcmp(argv[2] + strlen(argv[2]) - 4, ".wav")
                     ? strlen(argv[2]) - 4
                     : strlen(argv[2])),
           argv[2]);
  FILE *meta = fopen(json, "w");
  if (!meta) {
    fprintf(stderr, "soundtest: cannot write %s\n", json);
    return 1;
  }
  fprintf(meta, "{\"rate\": %u, \"frames\": %u, \"slots\": [", (unsigned)rate, (unsigned)frames);
  for (int i = 0; i < slot_count; i++) {
    fprintf(meta, "%s\n {\"label\": ", i ? "," : "");
    json_string(meta, slots[i].label);
    fprintf(meta, ", \"flow\": ");
    json_string(meta, flows[slots[i].flow].name);
    fprintf(meta, ", \"start\": %u, \"end\": %u, \"ended_by\": \"%s\"}", (unsigned)slots[i].start,
            (unsigned)(slots[i].end ? slots[i].end : frames),
            slots[i].ended_by ? slots[i].ended_by : "test end");
  }
  fprintf(meta, "\n]}\n");
  fclose(meta);
  printf("%s: %.1f s, %d plays, clipped samples %ld; slots in %s\n", argv[2],
         (double)frames / rate, slot_count, clipped, json);
  afx_shutdown();
  return 0;
}
#else
int main(int, char **) {
  snprintf(base, sizeof(base), "/pc/");
  int result = afx_init(firmware, sizeof(firmware));
  if (result) {
    printf("SOUNDTEST afx_init %d\n", result);
    return 1;
  }
  if (load_script("/pc/soundtest.txt")) return 1;
  printf("SOUNDTEST START\n");
  const uint64_t start = timer_us_gettime64();
  for (int next = 0; next < event_count;) {
    const event_t *e = &events[next];
    uint64_t now = timer_us_gettime64() - start;
    if (now < (uint64_t)e->ms * 1000) {
      thd_sleep((int)((e->ms * 1000ull - now) / 1000) ?: 1);
      continue;
    }
    if (e->op == OP_END) break;
    result = run_event(e, (uint32_t)(now / 1000));
    if (result && now - e->ms * 1000ull < 1000000) {
      thd_sleep(1);
      continue;
    }
    if (result) printf("SOUNDTEST %u ms: refused (%d)\n", (unsigned)e->ms, result);
    next++;
  }
  printf("SOUNDTEST END %d plays\n", slot_count);
  afx_shutdown();
  return 0;
}
#endif
