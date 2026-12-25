// RTTTLOutput must report the right notes for a ringtone (regression: in c.6
// the octave after the dot was ignored and the last note of a ringtone lost
// its sharp), also if the text is split into multiple writes. Invalid input must
// not hang. Exit code 0 = pass.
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

static int check(const char* rtttl, const std::vector<Note>& expected) {
  bool ok = notes.size() == expected.size();
  for (size_t j = 0; ok && j < notes.size(); j++) {
    ok = notes[j].freq == expected[j].freq && notes[j].msec == expected[j].msec;
  }
  if (!ok) {
    printf("%s: unexpected notes\n", rtttl);
    for (auto& n : notes) printf("  %.2f Hz, %d ms\n", n.freq, n.msec);
  }
  return ok ? 0 : 1;
}

static int runCase(const char* rtttl, const std::vector<Note>& expected) {
  size_t len = strlen(rtttl);
  int failures = 0;
  {
    // all in one write: the last note is played immediately
    notes.clear();
    RTTTLOutput<int16_t> out;
    out.setNoteCallback(onNote);
    out.begin();
    out.write((const uint8_t*)rtttl, len);
    failures += check(rtttl, expected);
  }
  {
    // single characters
    notes.clear();
    RTTTLOutput<int16_t> out;
    out.setNoteCallback(onNote);
    out.begin();
    for (size_t j = 0; j < len; j++) out.write((uint8_t)rtttl[j]);
    out.flush();
    failures += check(rtttl, expected);
  }
  // split into blocks of any size
  for (size_t size = 1; size <= len; size++) {
    notes.clear();
    RTTTLOutput<int16_t> out;
    out.setNoteCallback(onNote);
    out.setStreaming(true);
    out.begin();
    for (size_t j = 0; j < len; j += size) {
      out.write((const uint8_t*)rtttl + j, len - j < size ? len - j : size);
    }
    out.end();
    failures += check(rtttl, expected);
  }
  printf("%-34s %s\n", rtttl, failures == 0 ? "ok" : "FAIL");
  return failures;
}

// notes provided by separate writes, w/o streaming
static int runSeparateWrites() {
  notes.clear();
  RTTTLOutput<int16_t> out;
  out.setNoteCallback(onNote);
  out.begin();
  for (const char* str : {"t:d=4,o=5,b=120:", "c#", "8d6", "e."}) {
    out.write((const uint8_t*)str, strlen(str));
  }
  // a new ringtone is detected w/o begin()
  const char* next = "n:d=8,o=6,b=120:c";
  out.write((const uint8_t*)next, strlen(next));
  return check("separate writes",
               {{N_CS5, 500}, {N_D6, 250}, {N_E5, 750}, {N_C6, 250}});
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
  // b# is the c of the next octave and does not impact the other notes
  failures += runCase("t:d=4,o=5,b=120:b#,c,b#5,b#.6,c",
                      {{N_C6, 500}, {N_C5, 500}, {N_C6, 500}, {N_C7, 750},
                       {N_C5, 500}});
  // unsupported octave
  failures += runCase("t:d=4,o=5,b=120:b#8,c", {{0, 500}, {N_C5, 500}});
  // invalid duration
  failures += runCase("t:d=4,o=5,b=120:0c,0p", {{N_C5, 500}, {0, 500}});
  failures += runCase("t:d=0,o=5,b=120:c", {{N_C5, 500}});
  // incomplete header, unknown settings: must not hang
  for (const char* str : {"", "t", "t:", "t:d=4,o=5", "t:d=4,o="}) {
    failures += runCase(str, {});
  }
  failures += runCase("t:d=4,o=5,b=120,s=1,l=15:c", {{N_C5, 500}});
  failures += runCase("t:4,o=5,b=120:c", {{N_C5, 500}});
  // separators
  failures += runCase("t: d=4, o=5, b=120: c. 8d,\r\ne",
                      {{N_C5, 750}, {N_D5, 250}, {N_E5, 500}});
  failures += runSeparateWrites();

  printf("%s\n", failures == 0 ? "PASS" : "FAIL");
  exit(failures == 0 ? 0 : 1);
}

void loop() {}
