// The console's rumble files and how active rumbles mix. No game or Windows calls in here (iw-pad.cpp feeds it).
//   rumble/<name>: "RUMBLE\lowRumbleFile\<file>\highRumbleFile\<file>\duration\<s>\range\<units>\fadeWithDistance\0\broadcast\1"
//   rumble/<file>: "RUMBLEGRAPHFILE", the knot count, then that many "<time 0..1> <strength 0..1>" lines
struct RumbleCurve {
  int n;
  float knots[16][2];
  float at(float t) const {
    if (n <= 0) return 0;
    if (t <= knots[0][0]) return knots[0][1];
    for (int i = 1; i < n; i++)
      if (t <= knots[i][0]) {
        float span = knots[i][0] - knots[i - 1][0];
        return span <= 0 ? knots[i][1] : knots[i - 1][1] + (knots[i][1] - knots[i - 1][1]) * (t - knots[i - 1][0]) / span;
      }
    return knots[n - 1][1];
  }
};
struct RumbleDef {
  char name[64];
  RumbleCurve low, high;  // the big left motor and the small right one
  float msec, range;
  bool fade;       // strength falls linearly to 0 at `range`: get_rumble_ent in the game's _utility.gsc sets an
                   // intensity by moving the source (1 - intensity) * 1000 units away, with a range of 1000
  bool broadcast;  // felt by a player in range. Otherwise only by the player it plays on
};

// value of `key` in an info string, or false
bool rumble_info(const char* info, const char* key, char* out, size_t size) {
  if (*info == '\\') info++;
  for (size_t klen = strlen(key); *info;) {
    const char* k = info;
    const char* v = strchr(k, '\\');
    if (!v) return false;
    const char* end = strchr(v + 1, '\\');
    if (!end) end = v + 1 + strlen(v + 1);
    if (size_t(v - k) == klen && !strncmp(k, key, klen)) {
      size_t len = size_t(end - (v + 1));
      if (len >= size) return false;
      memcpy(out, v + 1, len);
      out[len] = 0;
      return true;
    }
    info = *end ? end + 1 : end;
  }
  return false;
}

bool parse_rumble_curve(const char* text, RumbleCurve& c) {
  constexpr char kMagic[] = "RUMBLEGRAPHFILE";
  c = {};
  if (strncmp(text, kMagic, sizeof kMagic - 1)) return false;
  char* p = const_cast<char*>(text) + sizeof kMagic - 1;
  char* next;
  long n = strtol(p, &next, 10);
  if (next == p || n < 1 || n > long(std::size(c.knots))) return false;
  p = next;
  for (int i = 0; i < n; i++)
    for (float& f : c.knots[i]) {
      f = strtof(p, &next);
      if (next == p || !std::isfinite(f)) return false;
      p = next;
    }
  c.n = int(n);
  return true;
}

// Reads rumble/<name> and its two curves through read(path, buf, size)
template <class Read> bool load_rumble(const char* name, Read read, RumbleDef& d) {
  d = {};
  char path[96], file[64], value[32], text[2048], curve[2048];
  snprintf(d.name, sizeof d.name, "%s", name);
  snprintf(path, sizeof path, "rumble/%s", name);
  if (!read(path, text, sizeof text) || strncmp(text, "RUMBLE\\", 7)) return false;
  auto number = [&](const char* key) { return rumble_info(text + 6, key, value, sizeof value) ? strtof(value, nullptr) : 0.0f; };
  d.msec = number("duration") * 1000;
  d.range = number("range");
  d.fade = number("fadeWithDistance") != 0;
  d.broadcast = number("broadcast") != 0;
  auto load = [&](const char* key, RumbleCurve& c) {
    if (!rumble_info(text + 6, key, file, sizeof file)) return false;
    snprintf(path, sizeof path, "rumble/%s", file);
    return read(path, curve, sizeof curve) && parse_rumble_curve(curve, c);
  };
  return d.msec > 0 && load("lowRumbleFile", d.low) && load("highRumbleFile", d.high);
}

struct ActiveRumble {
  const RumbleDef* def;  // null: free slot
  float start;           // game time, ms
  bool loop;
  int ent;               // -1: plays at pos
  float pos[3];
  float scale;
};

struct RumbleMixer {
  static constexpr int PLAYER = 0;  // the player's entity number in single player
  ActiveRumble active[32];

  void clear() { for (auto& a : active) a = {}; }

  void play(const RumbleDef* def, bool loop, int ent, const float* pos, float now, float volume = 1) {
    ActiveRumble* slot = nullptr;
    for (auto& a : active) {
      bool same = a.def == def && a.loop == loop && a.ent == ent && (ent >= 0 || !memcmp(a.pos, pos, sizeof a.pos));
      if (same) {
        if (!loop) { a.start = now; a.scale = volume; }  // a loop that already plays goes on
        return;
      }
      // a free slot, or else the oldest one (loops only when there is nothing but loops)
      auto older = [](const ActiveRumble& x, const ActiveRumble& y) { return x.loop != y.loop ? !x.loop : x.start < y.start; };
      if (!slot || (slot->def && (!a.def || older(a, *slot)))) slot = &a;
    }
    *slot = {def, now, loop, ent, {}, volume};
    if (ent < 0) memcpy(slot->pos, pos, sizeof slot->pos);
  }

  void stop(const char* name, int ent) {
    for (auto& a : active)
      if (a.def && a.ent == ent && !strcmp(a.def->name, name)) a = {};
  }

  // Motor strengths (0..1) at game time `now`. origin(ent) returns an entity's position, or null once it's gone.
  template <class Origin> void mix(float now, Origin origin, float& low, float& high) {
    low = high = 0;
    const float* player = origin(PLAYER);
    for (auto& a : active) {
      if (!a.def) continue;
      const float* from = a.ent < 0 ? a.pos : origin(a.ent);
      float age = now - a.start;
      if (!from || (!a.loop && age >= a.def->msec)) { a = {}; continue; }
      float scale = a.scale;
      if (a.ent < 0 || a.def->broadcast) {
        if (!player || a.def->range <= 0) continue;
        float x = from[0] - player[0], y = from[1] - player[1], z = from[2] - player[2];
        float dist = std::sqrt(x * x + y * y + z * z);
        if (dist > a.def->range) continue;
        if (a.def->fade) scale *= 1 - dist / a.def->range;
      } else if (a.ent != PLAYER) {
        continue;
      }
      float t = std::fmax(0.0f, a.loop ? std::fmod(age, a.def->msec) : age) / a.def->msec;
      low = std::fmax(low, a.def->low.at(t) * scale);
      high = std::fmax(high, a.def->high.at(t) * scale);
    }
    low = std::clamp(low, 0.0f, 1.0f);
    high = std::clamp(high, 0.0f, 1.0f);
  }
};
