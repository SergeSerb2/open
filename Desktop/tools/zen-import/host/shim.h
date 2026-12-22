// Stand-ins for the parts of //base, //sql and //url that the Zen reader uses,
// so that the product sources run on a machine without a Chromium build. This
// is a test tool and never ships. What it cannot prove: Chromium's own JSON
// reader, SQL wrapper and URL parser. SQL runs on the system's SQLite.
#pragma once
#include <sys/stat.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

template <typename T>
class raw_ref {
 public:
  raw_ref(T& t) : t_(&t) {}
  T* operator->() const { return t_; }
  T& operator*() const { return *t_; }
  T& get() const { return *t_; }

 private:
  T* t_;
};

#define FILE_PATH_LITERAL(x) x

namespace base {
template <typename T>
using span_t = std::span<T>;
template <typename T, size_t N = std::dynamic_extent>
using span = std::span<T, N>;

class Value;
struct Map;
class ListValue {
 public:
  ListValue();
  ListValue(ListValue&&) noexcept;
  ListValue& operator=(ListValue&&) noexcept;
  ~ListValue();
  size_t size() const;
  bool empty() const { return size() == 0; }
  const Value& operator[](size_t i) const;
  std::vector<Value>::const_iterator begin() const;
  std::vector<Value>::const_iterator end() const;
  std::vector<Value>::iterator begin();
  std::vector<Value>::iterator end();
  template <typename T>
  void Append(T&& v);

 private:
  std::unique_ptr<std::vector<Value>> v_;
};
class DictValue {
 public:
  DictValue();
  DictValue(DictValue&&) noexcept;
  DictValue& operator=(DictValue&&) noexcept;
  ~DictValue();
  bool contains(std::string_view k) const { return Find(k); }
  const Value* Find(std::string_view k) const;
  const std::string* FindString(std::string_view k) const;
  std::optional<int> FindInt(std::string_view k) const;
  std::optional<bool> FindBool(std::string_view k) const;
  std::optional<double> FindDouble(std::string_view k) const;
  const DictValue* FindDict(std::string_view k) const;
  const ListValue* FindList(std::string_view k) const;
  const DictValue* FindDictByDottedPath(std::string_view k) const;
  ListValue* EnsureList(std::string_view k);
  template <typename T>
  DictValue& Set(std::string_view k, T&& v) &;
  template <typename T>
  DictValue&& Set(std::string_view k, T&& v) && {
    return std::move(static_cast<DictValue&>(*this).Set(k, std::forward<T>(v)));
  }
  const Map& map() const { return *m_; }

 private:
  std::unique_ptr<Map> m_;
};
class Value {
 public:
  Value() = default;
  Value(bool b) : v_(b) {}
  Value(int i) : v_(i) {}
  Value(double d) : v_(d) {}
  Value(const char* s) : v_(std::string(s)) {}
  Value(std::string_view s) : v_(std::string(s)) {}
  Value(std::string s) : v_(std::move(s)) {}
  Value(DictValue d) : v_(std::move(d)) {}
  Value(ListValue l) : v_(std::move(l)) {}
  bool is_none() const { return v_.index() == 0; }
  bool is_bool() const { return v_.index() == 1; }
  bool is_int() const { return v_.index() == 2; }
  bool is_double() const { return v_.index() == 3; }
  bool is_string() const { return v_.index() == 4; }
  bool is_dict() const { return v_.index() == 5; }
  bool is_list() const { return v_.index() == 6; }
  bool GetBool() const { return std::get<1>(v_); }
  int GetInt() const { return std::get<2>(v_); }
  double GetDouble() const { return is_int() ? GetInt() : std::get<3>(v_); }
  const std::string& GetString() const { return std::get<4>(v_); }
  const DictValue& GetDict() const { return std::get<5>(v_); }
  const ListValue& GetList() const { return std::get<6>(v_); }
  ListValue& GetList() { return std::get<6>(v_); }
  const DictValue* GetIfDict() const { return std::get_if<5>(&v_); }
  Value Clone() const;

 private:
  std::variant<std::monostate, bool, int, double, std::string, DictValue,
               ListValue>
      v_;
};
struct Map : std::map<std::string, Value, std::less<>> {};
inline ListValue::ListValue() : v_(new std::vector<Value>) {}
inline ListValue::ListValue(ListValue&& o) noexcept : ListValue() {
  std::swap(v_, o.v_);
}
inline ListValue& ListValue::operator=(ListValue&& o) noexcept {
  std::swap(v_, o.v_);
  return *this;
}
inline ListValue::~ListValue() = default;
inline size_t ListValue::size() const { return v_->size(); }
inline const Value& ListValue::operator[](size_t i) const { return v_->at(i); }
inline auto ListValue::begin() const -> std::vector<Value>::const_iterator {
  return v_->begin();
}
inline auto ListValue::end() const -> std::vector<Value>::const_iterator {
  return v_->end();
}
inline auto ListValue::begin() -> std::vector<Value>::iterator {
  return v_->begin();
}
inline auto ListValue::end() -> std::vector<Value>::iterator {
  return v_->end();
}
template <typename T>
void ListValue::Append(T&& v) {
  v_->push_back(Value(std::forward<T>(v)));
}
inline DictValue::DictValue()
    : m_(new Map) {}
inline DictValue::DictValue(DictValue&& o) noexcept : DictValue() {
  std::swap(m_, o.m_);
}
inline DictValue& DictValue::operator=(DictValue&& o) noexcept {
  std::swap(m_, o.m_);
  return *this;
}
inline DictValue::~DictValue() = default;
inline const Value* DictValue::Find(std::string_view k) const {
  auto it = m_->find(k);
  return it == m_->end() ? nullptr : &it->second;
}
inline const std::string* DictValue::FindString(std::string_view k) const {
  auto* v = Find(k);
  return v && v->is_string() ? &v->GetString() : nullptr;
}
inline std::optional<int> DictValue::FindInt(std::string_view k) const {
  auto* v = Find(k);
  return v && v->is_int() ? std::optional(v->GetInt()) : std::nullopt;
}
inline std::optional<bool> DictValue::FindBool(std::string_view k) const {
  auto* v = Find(k);
  return v && v->is_bool() ? std::optional(v->GetBool()) : std::nullopt;
}
inline std::optional<double> DictValue::FindDouble(std::string_view k) const {
  auto* v = Find(k);
  return v && (v->is_int() || v->is_double()) ? std::optional(v->GetDouble())
                                              : std::nullopt;
}
inline const DictValue* DictValue::FindDict(std::string_view k) const {
  auto* v = Find(k);
  return v ? v->GetIfDict() : nullptr;
}
inline const ListValue* DictValue::FindList(std::string_view k) const {
  auto* v = Find(k);
  return v && v->is_list() ? &v->GetList() : nullptr;
}
inline const DictValue* DictValue::FindDictByDottedPath(
    std::string_view k) const {
  auto dot = k.find('.');
  if (dot == k.npos)
    return FindDict(k);
  auto* d = FindDict(k.substr(0, dot));
  return d ? d->FindDictByDottedPath(k.substr(dot + 1)) : nullptr;
}
inline ListValue* DictValue::EnsureList(std::string_view k) {
  auto it = m_->find(k);
  if (it == m_->end())
    it = m_->emplace(std::string(k), Value(ListValue())).first;
  return &it->second.GetList();
}
template <typename T>
DictValue& DictValue::Set(std::string_view k, T&& v) & {
  m_->insert_or_assign(std::string(k), Value(std::forward<T>(v)));
  return *this;
}

inline Value Value::Clone() const {
    if (is_dict()) {
      DictValue d;
      for (auto& [k, v] : GetDict().map())
        d.Set(k, v.Clone());
      return Value(std::move(d));
    }
    if (is_list()) {
      ListValue l;
      for (auto& v : GetList())
        l.Append(v.Clone());
      return Value(std::move(l));
    }
    Value c;
    std::visit(
        [&](const auto& x) {
          using X = std::decay_t<decltype(x)>;
          if constexpr (!std::is_same_v<X, DictValue> &&
                        !std::is_same_v<X, ListValue>)
            c.v_ = x;
        },
        v_);
    return c;
  }

inline bool IsStringUTF8(std::string_view s) {
  for (size_t i = 0; i < s.size();) {
    unsigned char c = s[i];
    size_t n = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : (c & 0xF0) == 0xE0 ? 3
               : c >= 0xF0 && c < 0xF5 ? 4 : 0;
    if (!n || i + n > s.size())
      return false;
    for (size_t j = 1; j < n; ++j)
      if ((s[i + j] & 0xC0) != 0x80)
        return false;
    i += n;
  }
  return true;
}

enum { JSON_PARSE_RFC = 0 };
class JSONReader {
 public:
  static std::optional<DictValue> ReadDict(std::string_view text, int) {
    if (!IsStringUTF8(text))
      return std::nullopt;
    JSONReader r{text};
    auto v = r.Parse(0);
    r.Space();
    if (!v || r.at_ != text.size() || !v->is_dict())
      return std::nullopt;
    return std::move(const_cast<DictValue&>(v->GetDict()));
  }

 private:
  JSONReader(std::string_view s) : s_(s) {}
  void Space() {
    while (at_ < s_.size() && std::string_view(" \t\r\n").contains(s_[at_]))
      ++at_;
  }
  bool Eat(char c) {
    Space();
    if (at_ < s_.size() && s_[at_] == c) {
      ++at_;
      return true;
    }
    return false;
  }
  std::optional<unsigned> Hex() {
    unsigned u = 0;
    if (at_ + 4 > s_.size() ||
        std::from_chars(s_.data() + at_, s_.data() + at_ + 4, u, 16).ptr !=
            s_.data() + at_ + 4)
      return std::nullopt;
    at_ += 4;
    return u;
  }
  std::optional<std::string> String() {
    if (!Eat('"'))
      return std::nullopt;
    std::string out;
    while (at_ < s_.size()) {
      char c = s_[at_++];
      if (c == '"')
        return out;
      if (static_cast<unsigned char>(c) < 0x20)
        return std::nullopt;
      if (c != '\\') {
        out += c;
        continue;
      }
      if (at_ == s_.size())
        return std::nullopt;
      c = s_[at_++];
      constexpr std::string_view from = "\"\\/bfnrt", to = "\"\\/\b\f\n\r\t";
      if (auto i = from.find(c); i != from.npos) {
        out += to[i];
        continue;
      }
      if (c != 'u')
        return std::nullopt;
      auto u = Hex();
      if (!u)
        return std::nullopt;
      unsigned p = *u;
      if (p >= 0xD800 && p < 0xDC00) {
        if (s_.substr(at_, 2) != "\\u")
          return std::nullopt;
        at_ += 2;
        auto low = Hex();
        if (!low || *low < 0xDC00 || *low > 0xDFFF)
          return std::nullopt;
        p = 0x10000 + ((p - 0xD800) << 10) + (*low - 0xDC00);
      } else if (p >= 0xDC00 && p < 0xE000) {
        return std::nullopt;
      }
      if (p < 0x80) {
        out += char(p);
      } else if (p < 0x800) {
        out += char(0xC0 | p >> 6);
        out += char(0x80 | (p & 63));
      } else if (p < 0x10000) {
        out += char(0xE0 | p >> 12);
        out += char(0x80 | (p >> 6 & 63));
        out += char(0x80 | (p & 63));
      } else {
        out += char(0xF0 | p >> 18);
        out += char(0x80 | (p >> 12 & 63));
        out += char(0x80 | (p >> 6 & 63));
        out += char(0x80 | (p & 63));
      }
    }
    return std::nullopt;
  }
  std::optional<Value> Parse(int depth) {
    Space();
    if (depth > 200 || at_ == s_.size())
      return std::nullopt;
    if (Eat('{')) {
      DictValue d;
      if (Eat('}'))
        return Value(std::move(d));
      do {
        auto k = String();
        if (!k || !Eat(':'))
          return std::nullopt;
        auto v = Parse(depth + 1);
        if (!v)
          return std::nullopt;
        d.Set(*k, std::move(*v));
      } while (Eat(','));
      return Eat('}') ? std::optional(Value(std::move(d))) : std::nullopt;
    }
    if (Eat('[')) {
      ListValue l;
      if (Eat(']'))
        return Value(std::move(l));
      do {
        auto v = Parse(depth + 1);
        if (!v)
          return std::nullopt;
        l.Append(std::move(*v));
      } while (Eat(','));
      return Eat(']') ? std::optional(Value(std::move(l))) : std::nullopt;
    }
    if (s_[at_] == '"') {
      auto s = String();
      return s ? std::optional(Value(std::move(*s))) : std::nullopt;
    }
    for (auto [word, value] : {std::pair("true", 1), {"false", 0}, {"null", 2}})
      if (s_.substr(at_).starts_with(word)) {
        at_ += std::string_view(word).size();
        return value == 2 ? Value() : Value(value == 1);
      }
    double x;
    auto r = std::from_chars(s_.data() + at_, s_.data() + s_.size(), x);
    if (r.ec != std::errc())
      return std::nullopt;
    std::string_view t = s_.substr(at_, r.ptr - s_.data() - at_);
    at_ += t.size();
    if (t.find_first_of(".eE") == t.npos && x >= -2147483648. &&
        x <= 2147483647.)
      return Value(int(x));
    return Value(x);
  }
  std::string_view s_;
  size_t at_ = 0;
};

inline void Write(const Value& v, std::string& out) {
  if (v.is_none()) {
    out += "null";
  } else if (v.is_bool()) {
    out += v.GetBool() ? "true" : "false";
  } else if (v.is_int()) {
    out += std::to_string(v.GetInt());
  } else if (v.is_double()) {
    char b[40];
    snprintf(b, sizeof b, "%.10g", v.GetDouble());
    out += b;
  } else if (v.is_string()) {
    out += '"';
    for (char c : v.GetString()) {
      if (c == '"' || c == '\\') {
        out += '\\';
        out += c;
      } else if (static_cast<unsigned char>(c) < 0x20) {
        char b[8];
        snprintf(b, sizeof b, "\\u%04x", c);
        out += b;
      } else {
        out += c;
      }
    }
    out += '"';
  } else if (v.is_dict()) {
    out += '{';
    bool first = true;
    for (auto& [k, x] : v.GetDict().map()) {
      if (!std::exchange(first, false))
        out += ',';
      Write(Value(k), out);
      out += ':';
      Write(x, out);
    }
    out += '}';
  } else {
    out += '[';
    bool first = true;
    for (auto& x : v.GetList()) {
      if (!std::exchange(first, false))
        out += ',';
      Write(x, out);
    }
    out += ']';
  }
}
inline std::optional<std::string> WriteJson(Value v) {
  std::string out;
  Write(v, out);
  return out;
}

enum TrimPositions { TRIM_ALL };
inline std::string_view TrimWhitespaceASCII(std::string_view s, TrimPositions) {
  while (!s.empty() && isspace(static_cast<unsigned char>(s.front())))
    s.remove_prefix(1);
  while (!s.empty() && isspace(static_cast<unsigned char>(s.back())))
    s.remove_suffix(1);
  return s;
}
inline void TrimString(std::string_view s, std::string_view chars,
                       std::string* out) {
  while (!s.empty() && chars.contains(s.front()))
    s.remove_prefix(1);
  while (!s.empty() && chars.contains(s.back()))
    s.remove_suffix(1);
  *out = std::string(s);
}
inline std::string_view TruncateUTF8ToByteSize(std::string_view s, size_t n) {
  if (s.size() <= n)
    return s;
  while (n && (s[n] & 0xC0) == 0x80)
    --n;
  return s.substr(0, n);
}
inline bool IsAsciiLower(char c) { return c >= 'a' && c <= 'z'; }
inline std::string ToLowerASCII(std::string_view s) {
  std::string o(s);
  for (char& c : o)
    if (c >= 'A' && c <= 'Z')
      c += 32;
  return o;
}
inline std::string ToUpperASCII(std::string_view s) {
  std::string o(s);
  for (char& c : o)
    if (IsAsciiLower(c))
      c -= 32;
  return o;
}
inline std::string StrCat(std::initializer_list<std::string_view> l) {
  std::string o;
  for (auto s : l)
    o += s;
  return o;
}
template <typename N>
std::string NumberToString(N n) {
  return std::to_string(n);
}
inline std::string HexEncode(std::string_view s) {
  std::string o;
  for (unsigned char c : s) {
    char b[3];
    snprintf(b, 3, "%02X", c);
    o += b;
  }
  return o;
}
std::string SHA1HashString(std::string_view s);

using TimeDelta = std::chrono::microseconds;
constexpr TimeDelta Days(int n) { return std::chrono::hours(24 * n); }
constexpr TimeDelta Microseconds(int64_t n) { return TimeDelta(n); }
class Time {
 public:
  static Time Now() {
    Time t;
    t.us = std::chrono::duration_cast<TimeDelta>(
               std::chrono::system_clock::now().time_since_epoch()).count();
    return t;
  }
  static Time UnixEpoch() { return Time(); }
  Time operator+(TimeDelta d) const { Time t = *this; t.us += d.count(); return t; }
  Time operator-(TimeDelta d) const { Time t = *this; t.us -= d.count(); return t; }
  auto operator<=>(const Time&) const = default;
  int64_t us = 0;
};

class FilePath {
 public:
  using StringType = std::string;
  FilePath() = default;
  explicit FilePath(std::string p) : p_(std::move(p)) {}
  const std::string& value() const { return p_; }
  bool empty() const { return p_.empty(); }
  FilePath AppendASCII(std::string_view s) const {
    return FilePath(p_ + "/" + std::string(s));
  }
  auto operator<=>(const FilePath&) const = default;

 private:
  std::string p_;
};
struct File {
  struct Info {
    int64_t size = 0;
    bool is_directory = false;
    Time last_modified;
  };
};
inline bool GetFileInfo(const FilePath& p, File::Info* i) {
  struct stat s;
  if (stat(p.value().c_str(), &s))
    return false;
  i->size = s.st_size;
  i->is_directory = S_ISDIR(s.st_mode);
  i->last_modified =
      Time() + Microseconds(s.st_mtim.tv_sec * 1000000LL + s.st_mtim.tv_nsec / 1000);
  return true;
}
inline bool PathExists(const FilePath& p) {
  return std::filesystem::exists(p.value());
}
inline bool DeleteFile(const FilePath& p) {
  std::error_code e;
  std::filesystem::remove(p.value(), e);
  return !e;
}
inline bool CopyFile(const FilePath& a, const FilePath& b) {
  std::error_code e;
  return std::filesystem::copy_file(
      a.value(), b.value(), std::filesystem::copy_options::overwrite_existing, e);
}
inline bool ReadFileToStringWithMaxSize(const FilePath& p, std::string* out,
                                        size_t max) {
  std::ifstream f(p.value(), std::ios::binary);
  if (!f)
    return false;
  out->assign(std::istreambuf_iterator<char>(f), {});
  return out->size() <= max;
}
inline std::optional<std::vector<uint8_t>> ReadFileToBytesWithMaxSize(
    const FilePath& p, size_t max) {
  std::string s;
  if (!ReadFileToStringWithMaxSize(p, &s, max))
    return std::nullopt;
  return std::vector<uint8_t>(s.begin(), s.end());
}
class FileEnumerator {
 public:
  enum { FILES, DIRECTORIES };
  // Matches a prefix and a suffix around one star.
  FileEnumerator(const FilePath& root, bool, int, std::string_view pattern) {
    std::error_code e;
    const auto star = pattern.find('*');
    for (auto& f : std::filesystem::directory_iterator(root.value(), e)) {
      auto name = f.path().filename().string();
      if (name.starts_with(pattern.substr(0, star)) &&
          name.ends_with(pattern.substr(star + 1)))
        files_.push_back(f.path().string());
    }
  }
  FilePath Next() {
    if (files_.empty())
      return FilePath();
    FilePath p(files_.back());
    files_.pop_back();
    return p;
  }

 private:
  std::vector<std::string> files_;
};
class ScopedTempDir {
 public:
  ~ScopedTempDir() {
    std::error_code e;
    if (!p_.empty())
      std::filesystem::remove_all(p_.value(), e);
  }
  bool CreateUniqueTempDir() {
    std::string t =
        (std::filesystem::temp_directory_path() / "zen-host-XXXXXX").string();
    if (!mkdtemp(t.data()))
      return false;
    p_ = FilePath(t);
    return true;
  }
  const FilePath& GetPath() const { return p_; }

 private:
  FilePath p_;
};
template <typename F, typename A>
auto BindRepeating(F f, A* a) {
  return [f, a](auto... rest) { f(a, rest...); };
}
struct SupportsUserData {
  struct Data {
    virtual ~Data() = default;
  };
};
// Only so that sidebar_file.h compiles. The reader uses one constant of it.
using OnceClosure = std::function<void()>;
using RepeatingClosure = std::function<void()>;
struct SequencedTaskRunner {};
struct OnTaskRunnerDeleter {
  void operator()(const void*) const {}
};
struct OneShotTimer {};
template <typename T>
struct WeakPtrFactory {
  explicit WeakPtrFactory(T*) {}
};
}  // namespace base
template <typename T>
using scoped_refptr = std::shared_ptr<T>;

// Splits off the scheme and requires a host for web pages.
class GURL {
 public:
  GURL() = default;
  explicit GURL(std::string_view s) : s_(s) {
    auto colon = s.find(':');
    if (colon == s.npos || colon == 0)
      return;
    scheme_ = base::ToLowerASCII(s.substr(0, colon));
    valid_ = std::ranges::all_of(scheme_, [](char c) {
      return isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '-' || c == '.';
    });
    if (SchemeIsHTTPOrHTTPS()) {
      auto rest = s.substr(colon + 1);
      valid_ &= rest.size() > 2 && rest.starts_with("//") && rest[2] != '/' &&
                rest.find(' ') == rest.npos;
    }
  }
  bool is_valid() const { return valid_; }
  bool SchemeIsHTTPOrHTTPS() const { return SchemeIs("http") || SchemeIs("https"); }
  bool SchemeIsFile() const { return SchemeIs("file"); }
  bool SchemeIs(std::string_view s) const { return scheme_ == s; }
  const std::string& spec() const { return s_; }

 private:
  std::string s_, scheme_;
  bool valid_ = false;
};

extern "C" {
struct sqlite3;
struct sqlite3_stmt;
int sqlite3_open(const char*, sqlite3**);
int sqlite3_close(sqlite3*);
int sqlite3_exec(sqlite3*, const char*, void*, void*, char**);
int sqlite3_prepare_v2(sqlite3*, const char*, int, sqlite3_stmt**, const char**);
int sqlite3_step(sqlite3_stmt*);
int sqlite3_reset(sqlite3_stmt*);
int sqlite3_finalize(sqlite3_stmt*);
int sqlite3_bind_int64(sqlite3_stmt*, int, long long);
long long sqlite3_column_int64(sqlite3_stmt*, int);
const unsigned char* sqlite3_column_text(sqlite3_stmt*, int);
const void* sqlite3_column_blob(sqlite3_stmt*, int);
int sqlite3_column_bytes(sqlite3_stmt*, int);
}
namespace sql {
class Statement;
struct DatabaseOptions {};
class Database {
 public:
  Database(DatabaseOptions, const char*) {}
  ~Database() { sqlite3_close(db_); }
  void set_error_callback(std::function<void(int, Statement*)> f) { fail_ = f; }
  bool Open(const base::FilePath& p) {
    if (sqlite3_open(p.value().c_str(), &db_) ||
        sqlite3_exec(db_, "PRAGMA locking_mode=EXCLUSIVE", 0, 0, 0) ||
        sqlite3_exec(db_, "PRAGMA journal_mode=TRUNCATE", 0, 0, 0)) {
      fail_(1, nullptr);
      return false;
    }
    return true;
  }
  sqlite3_stmt* GetReadonlyStatement(const char* q) {
    sqlite3_stmt* s = nullptr;
    if (sqlite3_prepare_v2(db_, q, -1, &s, nullptr))
      fail_(1, nullptr);
    return s;
  }
  std::function<void(int, Statement*)> fail_;

 private:
  sqlite3* db_ = nullptr;
};
class Statement {
 public:
  explicit Statement(sqlite3_stmt* s) : s_(s) {}
  Statement(const Statement&) = delete;
  ~Statement() { sqlite3_finalize(s_); }
  bool Step() { return s_ && (last_ = sqlite3_step(s_)) == 100; }
  bool Succeeded() const { return s_ && last_ == 101; }
  void Reset(bool) { sqlite3_reset(s_); }
  void BindInt64(int i, int64_t v) { sqlite3_bind_int64(s_, i + 1, v); }
  int64_t ColumnInt64(int i) { return sqlite3_column_int64(s_, i); }
  int ColumnInt(int i) { return int(ColumnInt64(i)); }
  std::string ColumnString(int i) {
    auto* t = reinterpret_cast<const char*>(sqlite3_column_text(s_, i));
    return t ? std::string(t, sqlite3_column_bytes(s_, i)) : std::string();
  }
  std::vector<uint8_t> ColumnBlobAsVector(int i) {
    auto* b = static_cast<const uint8_t*>(sqlite3_column_blob(s_, i));
    return b ? std::vector<uint8_t>(b, b + sqlite3_column_bytes(s_, i))
             : std::vector<uint8_t>();
  }

 private:
  sqlite3_stmt* s_;
  int last_ = 0;
};
}  // namespace sql
