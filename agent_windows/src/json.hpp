#pragma once
// JSON parser/serializer tối giản (đủ cho giao thức Agent <-> Server), không phụ thuộc thư viện ngoài.
#include <cctype>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace nbdh::json {

struct Value {
  enum Type { Null, Bool, Num, Str, Arr, Obj };
  Type type = Null;
  bool b = false;
  double n = 0;
  std::string s;
  std::vector<Value> a;
  std::map<std::string, Value> o;

  const Value& at(const std::string& k) const {
    static const Value nul;
    auto it = o.find(k);
    return it == o.end() ? nul : it->second;
  }
  std::string str(const std::string& d = "") const { return type == Str ? s : d; }
  double num(double d = 0) const { return type == Num ? n : d; }
  bool boolean(bool d = false) const {
    if (type == Bool) return b;
    if (type == Num) return n != 0;
    return d;
  }
};

inline void appendUtf8(std::string& out, unsigned cp) {
  if (cp < 0x80) out += (char)cp;
  else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
  else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
  else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
}

class Parser {
 public:
  explicit Parser(const std::string& t) : t_(t) {}
  bool parse(Value& out) {
    if (!value(out, 0)) return false;
    ws();
    return true;
  }
 private:
  const std::string& t_;
  size_t i_ = 0;

  void ws() { while (i_ < t_.size() && std::isspace((unsigned char)t_[i_])) i_++; }

  bool str(std::string& out) {
    if (i_ >= t_.size() || t_[i_] != '"') return false;
    i_++;
    while (i_ < t_.size()) {
      char c = t_[i_++];
      if (c == '"') return true;
      if (c != '\\') { out += c; continue; }
      if (i_ >= t_.size()) return false;
      char e = t_[i_++];
      switch (e) {
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'u': {
          if (i_ + 4 > t_.size()) return false;
          unsigned cp = (unsigned)std::strtoul(t_.substr(i_, 4).c_str(), nullptr, 16);
          i_ += 4;
          if (cp >= 0xD800 && cp < 0xDC00 && i_ + 6 <= t_.size() && t_[i_] == '\\' && t_[i_ + 1] == 'u') {
            unsigned lo = (unsigned)std::strtoul(t_.substr(i_ + 2, 4).c_str(), nullptr, 16);
            if (lo >= 0xDC00 && lo < 0xE000) { cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00); i_ += 6; }
          }
          appendUtf8(out, cp);
          break;
        }
        default: out += e;
      }
    }
    return false;
  }

  bool value(Value& v, int depth) {
    if (depth > 64) return false;
    ws();
    if (i_ >= t_.size()) return false;
    char c = t_[i_];
    if (c == '{') {
      i_++; v.type = Value::Obj; ws();
      if (i_ < t_.size() && t_[i_] == '}') { i_++; return true; }
      for (;;) {
        ws();
        std::string k;
        if (!str(k)) return false;
        ws();
        if (i_ >= t_.size() || t_[i_] != ':') return false;
        i_++;
        Value x;
        if (!value(x, depth + 1)) return false;
        v.o[k] = std::move(x);
        ws();
        if (i_ >= t_.size()) return false;
        if (t_[i_] == ',') { i_++; continue; }
        if (t_[i_] == '}') { i_++; return true; }
        return false;
      }
    }
    if (c == '[') {
      i_++; v.type = Value::Arr; ws();
      if (i_ < t_.size() && t_[i_] == ']') { i_++; return true; }
      for (;;) {
        Value x;
        if (!value(x, depth + 1)) return false;
        v.a.push_back(std::move(x));
        ws();
        if (i_ >= t_.size()) return false;
        if (t_[i_] == ',') { i_++; continue; }
        if (t_[i_] == ']') { i_++; return true; }
        return false;
      }
    }
    if (c == '"') { v.type = Value::Str; return str(v.s); }
    if (t_.compare(i_, 4, "true") == 0) { v.type = Value::Bool; v.b = true; i_ += 4; return true; }
    if (t_.compare(i_, 5, "false") == 0) { v.type = Value::Bool; v.b = false; i_ += 5; return true; }
    if (t_.compare(i_, 4, "null") == 0) { v.type = Value::Null; i_ += 4; return true; }
    char* end = nullptr;
    double d = std::strtod(t_.c_str() + i_, &end);
    if (end == t_.c_str() + i_) return false;
    v.type = Value::Num; v.n = d; i_ = (size_t)(end - t_.c_str());
    return true;
  }
};

inline bool parse(const std::string& text, Value& out) {
  Parser p(text);
  return p.parse(out);
}

inline std::string escape(const std::string& s) {
  std::string o;
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += (char)c;
    }
  }
  return o;
}

}  // namespace nbdh::json
