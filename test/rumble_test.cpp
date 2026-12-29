// Tests the file parser and mixer in src/rumble.inc without a game. Run: c++ -std=c++20 -o /tmp/rumble_test test/rumble_test.cpp && /tmp/rumble_test
#undef NDEBUG
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include "../src/rumble.inc"

bool read_file(const char* path, char* buf, int size) {
  const char* text = nullptr;
  if (!strcmp(path, "rumble/near")) text = "RUMBLE\\lowRumbleFile\\c\\highRumbleFile\\c\\duration\\1\\range\\100\\fadeWithDistance\\1\\broadcast\\1";
  if (!strcmp(path, "rumble/own")) text = "RUMBLE\\lowRumbleFile\\c\\highRumbleFile\\c\\duration\\1\\range\\0\\fadeWithDistance\\0\\broadcast\\0";
  if (!strcmp(path, "rumble/bad")) text = "RUMBLE\\lowRumbleFile\\junk\\highRumbleFile\\c\\duration\\1";
  if (!strcmp(path, "rumble/c")) text = "RUMBLEGRAPHFILE\n\n2\n0.0 1.0\n1.0 0.0\n";
  if (!strcmp(path, "rumble/junk")) text = "RUMBLEGRAPHFILE\n99\n";
  if (!text || int(strlen(text)) >= size) return false;
  strcpy(buf, text);
  return true;
}

int main() {
  RumbleDef near, own, bad;
  assert(load_rumble("near", read_file, near) && load_rumble("own", read_file, own));
  assert(!load_rumble("bad", read_file, bad) && !load_rumble("missing", read_file, bad));

  float origins[2][3] = {{0, 0, 0}, {50, 0, 0}}, low, high;
  auto origin = [&](int ent) -> const float* { return ent < 2 ? origins[ent] : nullptr; };
  auto is = [&](float want) { return std::fabs(low - want) < 0.001f && std::fabs(high - want) < 0.001f; };
  RumbleMixer m{};
  m.play(&own, false, 0, nullptr, 0);       // on the player: follows the curve, then stops
  m.mix(500, origin, low, high); assert(is(0.5f));
  m.mix(1000, origin, low, high); assert(is(0));
  m.play(&own, false, 1, nullptr, 0);       // on someone else and not broadcast: no rumble
  m.mix(0, origin, low, high); assert(is(0));
  m.clear();
  m.play(&near, true, 1, nullptr, 0);       // looping broadcast, halfway across its range
  m.mix(2000, origin, low, high); assert(is(0.5f));
  origins[1][0] = 101; m.mix(2000, origin, low, high); assert(is(0));
  origins[1][0] = 0; m.stop("near", 1); m.mix(2000, origin, low, high); assert(is(0));
  m.play(&near, true, 7, nullptr, 0);       // its entity is gone
  m.mix(0, origin, low, high); assert(is(0));
  puts("rumble ok");
}
