// RTTTLOutput must report the right notes for a ringtone (regression: in c.6
// the octave after the dot was ignored and the last note of a ringtone lost
// its sharp). Exit code 0 = pass.
#include <vector>

#include "AudioTools.h"

struct Note {
  float freq;
  int msec;
};

static std::vector<Note> notes;

static void onNote(float freq, int msec, int midi, void* ref) {
  notes.push_back({freq, msec});
}

static int runCase(const char* rtttl, const std::vector<Note>& expected) {
  notes.clear();
  RTTTLOutput<int16_t> out;
  out.setNoteCallback(onNote);
  out.begin();
  out.write((const uint8_t*)rtttl, strlen(rtttl));

  bool ok = notes.size() == expected.size();
  for (size_t j = 0; ok && j < notes.size(); j++) {
    ok = notes[j].freq == expected[j].freq && notes[j].msec == expected[j].msec;
  }
  printf("%-34s %s\n", rtttl, ok ? "ok" : "FAIL");
  if (!ok) {
    for (auto& n : notes) printf("  %.2f Hz, %d ms\n", n.freq, n.msec);
  }
  return ok ? 0 : 1;
}

void setup() {
  int failures = 0;
  // b=120: a quarter note is 500 ms
  failures += runCase("t:d=4,o=5,b=120:c,8c6,c#6",
                      {{N_C5, 500}, {N_C6, 250}, {N_CS6, 500}});
  // dot before the octave
  failures += runCase("t:d=4,o=5,b=120:c.6,e6", {{N_C6, 750}, {N_E6, 500}});
  failures += runCase("t:d=4,o=5,b=120:8f#.6,8p.,c",
                      {{N_FS6, 375}, {0, 375}, {N_C5, 500}});
  failures += runCase("t:d=4,o=5,b=120:c,c.6", {{N_C5, 500}, {N_C6, 750}});
  // dot after the octave
  failures += runCase("t:d=4,o=5,b=120:c6.,8f#6.,c.",
                      {{N_C6, 750}, {N_FS6, 375}, {N_C5, 750}});
  // sharp on the last note
  failures += runCase("t:d=4,o=5,b=120:c,c#", {{N_C5, 500}, {N_CS5, 500}});
  failures += runCase("t:d=4,o=5,b=120:c,8g#6", {{N_C5, 500}, {N_GS6, 250}});
  failures += runCase("t:d=4,o=5,b=120:c,g#.", {{N_C5, 500}, {N_GS5, 750}});

  printf("%s\n", failures == 0 ? "PASS" : "FAIL");
  exit(failures == 0 ? 0 : 1);
}

void loop() {}
