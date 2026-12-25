// Single bytes written to an AudioOutput or AudioStream must arrive exactly
// once and in the right sequence (regression: flush() did not clear the
// buffer). Also checks the MIDI number of all notes. Exit code 0 = pass.
#include <string>

#include "AudioTools.h"

// Base: AudioOutput or AudioStream; accepts max_len bytes per write
template <class Base>
struct Target : public Base {
  std::string received;
  size_t max_len = 1000;
  size_t write(const uint8_t* data, size_t len) override {
    if (len > max_len) len = max_len;
    received.append((const char*)data, len);
    return len;
  }
};

static int check(const char* name, bool ok) {
  printf("%-34s %s\n", name, ok ? "ok" : "FAIL");
  return ok ? 0 : 1;
}

template <class Base>
static int testWrite(const char* name) {
  const std::string text = "0123456789abcdefghijklmnopqrstuvwxyz";
  int failures = 0;
  for (size_t max_len : {1000, 3, 1}) {
    Target<Base> out;
    out.max_len = max_len;
    size_t accepted = 0;
    for (char c : text) accepted += ((Print&)out).write((uint8_t)c);
    for (int j = 0; j < 20; j++) out.flush();
    failures += check(name, accepted == text.size() && out.received == text);
  }
  // nothing is lost if the target is blocked temporarily
  Target<Base> out;
  out.max_len = 0;
  size_t accepted = 0;
  for (char c : text) accepted += ((Print&)out).write((uint8_t)c);
  out.max_len = 1000;
  out.flush();
  out.flush();
  failures += check(name, accepted == MAX_SINGLE_CHARS &&
                              out.received == text.substr(0, accepted));
  return failures;
}

void setup() {
  int failures = 0;
  failures += testWrite<AudioOutput>("AudioOutput");
  failures += testWrite<AudioStream>("AudioStream");

  // C0 is MIDI note 12
  MusicalNotes notes;
  bool ok = true;
  for (int j = 0; j < notes.frequencyCount(); j++) {
    ok = ok && notes.frequencyToMidiNote(notes.frequency((uint16_t)j)) == j + 12;
  }
  failures += check("frequencyToMidiNote", ok);

  printf("%s\n", failures == 0 ? "PASS" : "FAIL");
  exit(failures == 0 ? 0 : 1);
}

void loop() {}
