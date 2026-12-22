// Twist, the mark of Open Desktop: a striped hot-air balloon that leans out of
// the morning clouds. A small path tracer over signed distance functions.
//
//   twist <layer> <look> <pixels> <samples> <out>   layer: clouds, balloon, front,
//                                                   sea (the clouds alone)
//   twist profile                                   radius for 1025 polar angles
//
// Writes 8-bit RGBA rows, sRGB, straight alpha. Every layer is complete: nothing
// is cut out where another layer covers it. Layers still shade each other.
// "look" is the pixel size of the icon the layer is for; below 64 the drawing
// has fewer stripes, thicker ropes and a larger balloon.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <utility>
#include <vector>

constexpr float kPi = 3.14159265f;

struct Vec {
  float x = 0, y = 0, z = 0;
};
Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec operator*(Vec a, Vec b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float length(Vec a) { return std::sqrt(dot(a, a)); }
Vec normalize(Vec a) { return a * (1 / length(a)); }
float clamp(float x, float a = 0, float b = 1) { return std::min(std::max(x, a), b); }
float mix(float a, float b, float t) { return a + (b - a) * t; }
Vec mix(Vec a, Vec b, float t) { return a + (b - a) * t; }
float smoothstep(float a, float b, float x) {
  float t = clamp((x - a) / (b - a));
  return t * t * (3 - 2 * t);
}
float smooth_min(float a, float b, float k) {
  float h = clamp(.5f + .5f * (b - a) / k);
  return mix(b, a, h) - k * h * (1 - h);
}
Vec rotate_z(Vec p, float a) {
  float c = std::cos(a), s = std::sin(a);
  return {c * p.x - s * p.y, s * p.x + c * p.y, p.z};
}
Vec rotate_y(Vec p, float a) {
  float c = std::cos(a), s = std::sin(a);
  return {c * p.x + s * p.z, p.y, c * p.z - s * p.x};
}
Vec color(unsigned hex) {
  auto linear = [](float c) {
    c /= 255;
    return c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
  };
  return {linear(hex >> 16 & 255), linear(hex >> 8 & 255), linear(hex & 255)};
}

const Vec kFlame = color(0xf4511a), kCloth = color(0xfff1d8), kWicker = color(0xc07a35),
          kRim = color(0xa8501c), kCloud = color(0xfaf8f6), kShade = color(0xb4b6e2);

const Vec kSun = normalize({-.55f, .75f, .75f}), kSunlight{1.0f, .90f, .74f};

// ---------------------------------------------------------------- the drawing

struct Look {
  float gores = 10;      // stripes around the balloon
  float puff = .09f;     // how far a stripe bulges
  float yaw = .35f;      // turns the stripes around the axis
  float rope = .026f;    // radius; 0 leaves the ropes out
  float basket = .30f;   // half width
  float drop = 1.66f;    // from the middle of the balloon to the rim of the basket
  float weave = 1;       // depth of the wicker
  float zoom = 1.73f;    // half the height of the picture
  float x = .03f, y = -.52f;  // middle of the picture
};
Look look;

constexpr float kLean = -.24f, kTwist = .62f, kMouth = .29f, kMouthY = -1.22f;

// The envelope is star-shaped around its middle: one radius per polar angle.
float profile[1025];

void make_profile() {
  struct Polar {
    float angle, radius;
  };
  std::vector<Polar> points;
  auto crown = [](float t, float& x, float& y) {
    float a = kPi / 2 * (1 - t / .6f * 1.28f), c = std::cos(a), s = std::sin(a), e = 2 / 2.1f;
    x = std::pow(std::fabs(c), e);
    y = std::copysign(std::pow(std::fabs(s), e), s);
  };
  float cx, cy, bx, by;
  crown(.6f, cx, cy);
  crown(.595f, bx, by);
  float l = std::hypot(cx - bx, cy - by), tx = (cx - bx) / l, ty = (cy - by) / l, d = cy - kMouthY;
  for (int i = 0; i <= 3000; i++) {
    float t = i / 3000.f, x, y;
    if (t < .6f) {
      crown(t, x, y);
    } else {  // a Bezier curve from the crown to the mouth
      float u = (t - .6f) / .4f, v = 1 - u, a = v * v * v, b = 3 * v * v * u, c = 3 * v * u * u, e = u * u * u;
      x = a * cx + b * (cx + tx * d * .42f) + c * (kMouth + .09f) + e * kMouth;
      y = a * cy + b * (cy + ty * d * .42f) + c * (kMouthY + d * .36f) + e * kMouthY;
    }
    points.push_back({std::atan2(x, y), std::hypot(x, y)});
  }
  float edge = std::atan2(kMouth, kMouthY);
  for (int i = 0; i <= 200; i++) {
    float a = edge + (kPi - edge) * i / 200;
    points.push_back({a, kMouthY / std::cos(a)});
  }
  size_t j = 0;
  for (int i = 0; i <= 1024; i++) {
    float a = kPi * i / 1024;
    while (j + 1 < points.size() && points[j + 1].angle < a) j++;
    Polar p = points[j], q = points[std::min(j + 1, points.size() - 1)];
    float w = q.angle - p.angle;
    profile[i] = mix(p.radius, q.radius, w > 1e-7f ? clamp((a - p.angle) / w) : 0);
  }
  for (int n = 0; n < 3; n++) {
    float old[1025];
    std::copy(profile, profile + 1025, old);
    for (int i = 0; i <= 1024; i++)
      profile[i] = (old[std::abs(i - 1)] + 2 * old[i] + old[i < 1024 ? i + 1 : 1023]) / 4;
  }
}

enum Material { kEnvelope, kHem, kRope, kWeave, kBand, kVapor };

struct Hit {
  float distance = 1e9f;
  Material material = kVapor;
  float a = 0, b = 0;  // stripe and height on the envelope, shade on the wicker
  void add(float d, Material m, float u = 0, float v = 0) {
    if (d < distance) *this = {d, m, u, v};
  }
};

float stripe(float angle, float polar) {
  return (angle + look.yaw + kTwist * (polar - 1.2f)) / (2 * kPi) * look.gores;
}

void envelope(Hit& hit, Vec p) {
  float r = length(p);
  if (r > 2.2f) return hit.add(r - 1.75f, kEnvelope);
  float flat = std::hypot(p.x, p.z), polar = std::atan2(flat, p.y);
  float at = polar / kPi * 1024;
  int i = std::min(1023, int(at));
  float u = stripe(std::atan2(p.x, p.z), polar), f = u - std::floor(u);
  float bulge = std::sqrt(std::max(0.f, 4 * f * (1 - f))) - .72f;
  float side = smoothstep(.05f, .75f, polar) * (1 - smoothstep(2.0f, 2.75f, polar) * .75f);
  hit.add((r - mix(profile[i], profile[i + 1], at - i) * (1 + look.puff * bulge * side)) * .62f, kEnvelope, u, p.y);
}

float box(Vec p, float x, float y, float z, float r) {
  Vec q{std::fabs(p.x) - x + r, std::fabs(p.y) - y + r, std::fabs(p.z) - z + r};
  return length({std::max(q.x, 0.f), std::max(q.y, 0.f), std::max(q.z, 0.f)}) +
         std::min(std::max(q.x, std::max(q.y, q.z)), 0.f) - r;
}

float capsule(Vec p, Vec a, Vec b, float r) {
  Vec pa = p - a, ba = b - a;
  return length(pa - ba * clamp(dot(pa, ba) / dot(ba, ba))) - r;
}

// A cord around the square basket.
float square_ring(Vec p, float half, float corner, float cord) {
  float x = std::max(std::fabs(p.x) - (half - corner), 0.f), z = std::max(std::fabs(p.z) - (half - corner), 0.f);
  return std::hypot(std::hypot(x, z) - corner, p.y) * .95f - cord;
}

// The rim is at the origin.
void basket(Hit& hit, Vec p) {
  float w = look.basket, h = w * 1.35f;
  float near = length(p + Vec{0, h / 2, 0}) - w * 2.0f;
  if (near > w) return hit.add(near, kWeave);
  Vec q = p + Vec{0, h / 2, 0};
  float level = q.y / h, taper = 1 + .26f * level;
  Vec s{q.x / taper, q.y, q.z / taper};
  // Seven rows of wicker between the rim and the band at the foot.
  float row = (level + .5f) * 7, f = row - std::floor(row), round = std::sqrt(std::max(0.f, 4 * f * (1 - f)));
  float along = (std::fabs(s.x) > std::fabs(s.z) ? s.z : s.x) / w;
  float over = std::sin(along * 3.5f * kPi + (int(std::floor(row)) & 1 ? kPi : 0));
  float weave = round * (.6f + .4f * over) * look.weave * smoothstep(-.47f, -.36f, level);
  float wall = (box(s, w * .9f, h / 2, w * .9f, w * .16f) - weave * w * .045f) * .7f;
  float inside = box(q - Vec{0, h * .35f, 0}, w * .78f, h / 2, w * .78f, w * .2f) * .7f;
  hit.add(std::max(wall, -inside), kWeave, mix(.75f, weave, look.weave));
  hit.add(square_ring(p - Vec{0, w * .02f, 0}, w * .95f, w * .34f, w * .165f), kBand);
  hit.add(square_ring(q + Vec{0, h * .455f, 0}, w * .80f, w * .26f, w * .085f), kBand);
}

struct Puff {
  float x, y, z, r;
};
// The clouds behind. Only the basket throws a shadow on them.
const std::vector<Puff> kFar = {
    {-1.12f, -2.12f, -.9f, .50f}, {-.66f, -2.24f, -.8f, .38f}, {-1.60f, -2.32f, -.8f, .44f}, {-.20f, -2.34f, -.8f, .40f},
    {.80f, -2.06f, -.9f, .56f},   {1.30f, -2.20f, -.8f, .44f}, {.30f, -2.30f, -.8f, .40f},   {1.78f, -2.44f, -.9f, .42f},
};
const std::vector<Puff> kNear = {
    {-1.50f, -2.50f, .25f, .38f}, {-1.02f, -2.50f, .35f, .36f}, {-.52f, -2.60f, .10f, .45f}, {-.02f, -2.52f, .20f, .37f},
    {.48f, -2.54f, .35f, .36f},   {.98f, -2.50f, .30f, .40f},   {1.52f, -2.56f, .20f, .40f},
};

float clouds(Vec p, const std::vector<Puff>& puffs) {
  float d = 1e9f;
  for (const Puff& s : puffs) d = smooth_min(d, length(p - Vec{s.x, s.y, s.z}) - s.r, .10f);
  return d * .9f;
}

enum Layer { kClouds = 1, kBalloon = 2, kFront = 4, kBasket = 8, kSea = 16 };

Hit scene(Vec p, int layers) {
  Hit hit;
  if (layers & (kClouds | kSea)) hit.add(clouds(p, kFar), kVapor);
  if (layers & kFront) hit.add(clouds(p, kNear), kVapor);
  if (layers & (kBalloon | kBasket)) {
    p = rotate_z(p, -kLean);
    if (layers & kBalloon) {
      envelope(hit, p);
      hit.add(std::hypot(std::hypot(p.x, p.z) - kMouth + .005f, p.y + 1.2f) * .8f - .032f, kHem);
    }
    p = rotate_y(p, .35f);
    basket(hit, p + Vec{0, look.drop, 0});
    if (look.rope > 0 && layers & kBalloon) {
      Vec q{std::fabs(p.x), p.y, std::fabs(p.z)};  // the four ropes are mirrored
      float top = kMouth * .72f, foot = look.basket * .76f;
      hit.add(capsule(q, {top, -1.17f, top * .8f}, {foot, -look.drop, foot}, look.rope), kRope);
    }
  }
  return hit;
}

Vec albedo(const Hit& hit, Vec n, Vec& glow, float& rough, float& shine) {
  switch (hit.material) {
    case kEnvelope: {
      Vec c = int(std::floor(hit.a)) & 1 ? kCloth : kFlame;
      glow = c * (smoothstep(-.2f, -1.2f, hit.b) * .16f);  // the burner lights the mouth
      return c;
    }
    case kHem: return kCloth * .95f;
    case kRope: return kCloth;
    case kWeave: return kWicker * mix(.80f, 1.05f, clamp(hit.a));
    case kBand: rough = .38f; return kRim;
    case kVapor: shine = 0; return mix(kShade, kCloud, smoothstep(-.35f, .75f, dot(n, kSun)));
  }
  return {};
}

// ------------------------------------------------------------------- the light


Vec sky(Vec d) { return mix(Vec{.62f, .55f, .52f}, Vec{.62f, .78f, 1.02f}, clamp(d.y * .5f + .5f)) * .72f; }

struct Random {
  uint64_t s;
  float operator()() {
    s ^= s << 13, s ^= s >> 7, s ^= s << 17;
    return (s >> 40) / 16777216.f;
  }
};

Vec around(Vec n, Random& random) {
  float a = 2 * kPi * random(), z = 2 * random() - 1, r = std::sqrt(1 - z * z);
  return normalize(n + Vec{r * std::cos(a), r * std::sin(a), z} * .999f);
}

bool march(Vec o, Vec d, float far, float& t, Hit& hit, int layers, int steps) {
  for (int i = 0; i < steps && t < far; i++) {
    hit = scene(o + d * t, layers);
    if (hit.distance < .0006f + .00012f * t) return true;
    t += hit.distance;
  }
  return false;
}

bool shadowed(Vec p, Vec d, int layers) {
  Hit hit;
  float t = .004f;
  return march(p, d, 8, t, hit, layers, 90);
}

Vec normal(Vec p, int layers) {
  Vec n;
  for (Vec k : {Vec{1, -1, -1}, Vec{-1, -1, 1}, Vec{-1, 1, -1}, Vec{1, 1, 1}})
    n = n + k * scene(p + k * .0012f, layers).distance;
  return normalize(n);
}

// Returns false if the camera sees nothing of the layer.
bool trace(Vec o, Vec d, int layer, Random& random, Vec& light) {
  int layers = layer;  // the camera sees one layer; the light sees its whole world
  Vec through{1, 1, 1};
  for (int bounce = 0; bounce < 5; bounce++) {
    float t = bounce ? .004f : 0;
    Hit hit;
    if (!march(o, d, bounce ? 9 : 20, t, hit, layers, 220)) {
      if (!bounce) return false;
      light = light + through * sky(d);
      return true;
    }
    Vec p = o + d * t, n = normal(p, layers);
    if (!bounce && layer != kSea) layers = layer == kClouds ? kClouds | kBasket : kBalloon | kFront;
    if (dot(n, d) > 0) n = n * -1;
    Vec glow;
    float rough = .45f, shine = .04f;
    Vec surface = albedo(hit, n, glow, rough, shine);
    light = light + through * glow;
    p = p + n * .004f;
    Vec sun = normalize(kSun + around(kSun, random) * .12f), mirror = normalize(d - n * (2 * dot(d, n)));
    float lit = dot(n, sun) <= 0 ? 0 : !shadowed(p, sun, layers) ? 1 : layers & kBasket ? .45f : 0;  // thin on mist
    float fresnel = shine + (1 - shine) * std::pow(1 - clamp(-dot(n, d)), 5.f) * .35f;
    float lobe = std::pow(std::max(0.f, dot(mirror, sun)), 2 / (rough * rough * rough)) * .5f / (rough * rough);
    light = light + through * kSunlight * (fresnel * lobe * lit);
    if (random() < fresnel) {
      d = normalize(mirror + around(mirror, random) * rough);
      if (dot(d, n) <= 0) return true;
      o = p;
      continue;
    }
    through = through * surface;
    float wrap = (dot(n, sun) + .12f) / 1.12f;  // cloth and vapor let some light through
    if (dot(n, sun) <= 0) lit = 1;
    if (wrap > 0) light = light + through * kSunlight * (wrap * lit);
    d = around(n, random);
    o = p;
    if (bounce > 1) {
      float keep = std::max(through.x, std::max(through.y, through.z));
      if (random() > keep) return true;
      through = through * (1 / keep);
    }
  }
  return true;
}

uint8_t encode(float c) {
  if (c > .72f) c = .72f + .28f * (1 - std::exp((.72f - c) / .28f));
  c = c <= .0031308f ? 12.92f * c : 1.055f * std::pow(c, 1 / 2.4f) - .055f;
  return uint8_t(clamp(c) * 255 + .5f);
}

int main(int argc, char** argv) {
  make_profile();
  if (argc == 2 && !std::strcmp(argv[1], "profile")) {
    for (float r : profile) std::printf("%.5f\n", r);
    return 0;
  }
  if (argc != 6) return std::fprintf(stderr, "usage: twist <layer> <look> <pixels> <samples> <out>\n"), 2;
  int layer = kBalloon;
  for (auto [name, value] : {std::pair{"clouds", kClouds}, {"front", kFront}, {"sea", kSea}})
    if (!std::strcmp(argv[1], name)) layer = value;
  int size = std::atoi(argv[2]), n = std::atoi(argv[3]), samples = std::atoi(argv[4]);
  if (size < 64) look = {8, .09f, .42f, .045f, .34f, 1.62f, .5f, 1.66f, .02f, -.50f};
  if (size < 32) look = {6, .07f, .62f, 0, .37f, 1.50f, 0, 1.56f, -.02f, -.45f};
  std::vector<uint8_t> image(size_t(n) * n * 4);
  std::atomic<int> next{0};
  auto work = [&] {
    for (int y; (y = next++) < n;)
      for (int x = 0; x < n; x++) {
        Random random{(y * 7919ull + x * 104729ull + 1) * 0x9E3779B97F4A7C15ull | 1};
        Vec sum;
        int seen = 0;
        for (int i = 0; i < samples; i++) {
          // Two uniform numbers per axis give a tent filter, wider than a pixel.
          float u = (x + .5f + (random() + random() - 1) * .8f) / n * 2 - 1;
          float v = 1 - (y + .5f + (random() + random() - 1) * .8f) / n * 2;
          Vec eye{look.x, look.y, 9}, at{look.x + u * look.zoom, look.y + v * look.zoom, 0}, light;
          if (!trace(eye, normalize(at - eye), layer, random, light)) continue;
          float peak = std::max(light.x, std::max(light.y, light.z));
          sum = sum + (peak > 2.5f ? light * (2.5f / peak) : light);
          seen++;
        }
        if (!seen) continue;
        sum = sum * (1.f / seen);
        uint8_t* out = &image[(size_t(y) * n + x) * 4];
        out[0] = encode(sum.x), out[1] = encode(sum.y), out[2] = encode(sum.z);
        out[3] = uint8_t(255.f * seen / samples + .5f);
      }
  };
  std::vector<std::thread> pool;
  const char* threads = std::getenv("THREADS");
  for (int i = 0; i < (threads ? std::atoi(threads) : 6); i++) pool.emplace_back(work);
  for (std::thread& t : pool) t.join();
  FILE* f = std::fopen(argv[5], "wb");
  if (!f || std::fwrite(image.data(), 1, image.size(), f) != image.size() || std::fclose(f)) return 1;
}
