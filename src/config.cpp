// config.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
//
// The MIT License (MIT)
//
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//

#include "config.h"

#include "vscptokens.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

using json   = nlohmann::json;
namespace fs = std::filesystem;

namespace vscpllm {

namespace {

std::string
upper(std::string s)
{
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
  return s;
}

std::string
lower(std::string s)
{
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

/// Classes whose types are the measurement types
bool
measurementTypes(uint16_t c)
{
  return (10 == c) || (60 == c) || (65 == c) || (70 == c) || (85 == c) || (1040 == c) || (1060 == c);
}

/// "VSCP_TYPE_MEASUREMENT_" for VSCP_CLASS1_MEASUREMENT
std::string
typePrefix(uint16_t vscpClass)
{
  if ((vscpClass >= 512) && (vscpClass < 1024)) {
    vscpClass = static_cast<uint16_t>(vscpClass - 512);
  }
  if (measurementTypes(vscpClass)) {
    return "VSCP_TYPE_MEASUREMENT_";
  }
  const std::string cls = classToken(vscpClass);
  for (const char* head : { "VSCP_CLASS1_", "VSCP_CLASS2_" }) {
    if (0 == cls.rfind(head, 0)) {
      return "VSCP_TYPE_" + cls.substr(std::strlen(head)) + "_";
    }
  }
  return "";
}

} // namespace

int
lookupToken(const std::string& name, bool isClass)
{
  const std::string up = upper(name);
  if (isClass) {
    for (const auto& t : vscptokens::class_tokens) {
      if (up == t.name) {
        return t.value;
      }
    }
  }
  else {
    for (const auto& t : vscptokens::type_tokens) {
      if (up == t.name) {
        return t.value;
      }
    }
  }
  return -1;
}

ClassType
parseClassType(const std::string& text)
{
  auto part = [&](const std::string& s, bool isClass) -> int {
    const auto first = s.find_first_not_of(" \t");
    const auto last  = s.find_last_not_of(" \t");
    if (std::string::npos == first) {
      throw ConfigError("Empty class or type in '" + text + "'");
    }
    const std::string v = s.substr(first, last - first + 1);
    if ("*" == v) {
      return -1;
    }
    if (std::isalpha(static_cast<unsigned char>(v[0]))) {
      const int n = lookupToken(v, isClass);
      if (n < 0) {
        const bool other = (lookupToken(v, !isClass) >= 0);
        throw ConfigError("'" + v + "' in '" + text + "' is not a " + (isClass ? "class" : "type") + " token" +
                          (other ? std::string(" (it is a ") + (isClass ? "type" : "class") + " token)"
                                 : std::string(" of vscp-class.h/vscp-type.h")));
      }
      return n;
    }
    size_t used = 0;
    long n      = 0;
    try {
      n = std::stol(v, &used, 0);
    }
    catch (...) {
      used = 0;
    }
    if ((used != v.size()) || (n < 0) || (n > 0xffff)) {
      throw ConfigError("'" + v + "' in '" + text + "' is not a class/type number, token or *");
    }
    return static_cast<int>(n);
  };
  ClassType ct;
  const auto colon = text.find(':');
  if (std::string::npos == colon) {
    ct.vscpClass = part(text, true);
  }
  else {
    ct.vscpClass = part(text.substr(0, colon), true);
    ct.vscpType  = part(text.substr(colon + 1), false);
  }
  return ct;
}

std::string
classToken(uint16_t vscpClass)
{
  for (const auto& t : vscptokens::class_tokens) {
    if (vscpClass == t.value) {
      return t.name;
    }
  }
  return std::to_string(vscpClass);
}

std::string
typeToken(uint16_t vscpClass, uint16_t vscpType)
{
  const std::string prefix = typePrefix(vscpClass);
  if (!prefix.empty()) {
    for (const auto& t : vscptokens::type_tokens) {
      if ((vscpType == t.value) && (0 == std::string(t.name).rfind(prefix, 0))) {
        return t.name;
      }
    }
  }
  return std::to_string(vscpType);
}

std::string
typeWord(uint16_t vscpClass, uint16_t vscpType)
{
  const std::string prefix = typePrefix(vscpClass);
  const std::string token  = typeToken(vscpClass, vscpType);
  if (!prefix.empty() && (0 == token.rfind(prefix, 0))) {
    std::string w = lower(token.substr(prefix.size()));
    std::replace(w.begin(), w.end(), '_', ' ');
    return w;
  }
  return "type " + token;
}

GuidPattern
parseGuidPattern(const std::string& text)
{
  GuidPattern p;
  std::string s;
  for (const char c : text) {
    if (!std::isspace(static_cast<unsigned char>(c))) {
      s += c;
    }
  }
  if (s.empty() || ("*" == s) || ("-" == s)) {
    return p; // Any
  }
  size_t pos = 0;
  for (int i = 0; i < 16; i++) {
    const size_t end    = s.find(':', pos);
    const std::string b = s.substr(pos, (std::string::npos == end) ? std::string::npos : end - pos);
    if (("*" == b) || ("**" == b)) {
      p.mask[i] = 0;
    }
    else {
      size_t used     = 0;
      unsigned long n = 0;
      try {
        n = std::stoul(b, &used, 16);
      }
      catch (...) {
        used = 0;
      }
      if (b.empty() || (b.size() > 2) || (used != b.size()) || (n > 0xff)) {
        throw ConfigError("'" + text + "' is not a GUID like FF:FF:FF:FF:FF:FF:FF:FE:00:00:00:00:00:00:00:*");
      }
      p.guid[i] = static_cast<uint8_t>(n);
      p.mask[i] = 0xff;
    }
    if (15 == i) {
      if (std::string::npos != end) {
        throw ConfigError("'" + text + "' has more than 16 bytes");
      }
    }
    else if (std::string::npos == end) {
      throw ConfigError("'" + text + "' has fewer than 16 bytes");
    }
    pos = end + 1;
  }
  return p;
}

bool
GuidPattern::any(void) const
{
  for (int i = 0; i < 16; i++) {
    if (0 != mask[i]) {
      return false;
    }
  }
  return true;
}

std::string
guidToString(const uint8_t* guid)
{
  static const char digits[] = "0123456789ABCDEF";
  std::string out(47, ':');
  for (size_t i = 0; i < 16; i++) {
    out[3 * i]     = digits[guid[i] >> 4];
    out[3 * i + 1] = digits[guid[i] & 0x0f];
  }
  return out;
}

int
parseTimeOfDay(const std::string& text, const std::string& what)
{
  int h = -1, m = -1;
  char extra = 0;
  if ((2 != std::sscanf(text.c_str(), "%d:%d%c", &h, &m, &extra)) || (h < 0) || (h > 24) || (m < 0) || (m > 59) ||
      ((24 == h) && (0 != m))) {
    throw ConfigError(what + ": '" + text + "' is not a time of day like 22:30");
  }
  return (h * 60 + m) % (24 * 60);
}

std::string
timeOfDayText(int minutes)
{
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%02d:%02d", (minutes / 60) % 24, minutes % 60);
  return buf;
}

std::string
readTextFile(const std::string& path)
{
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    throw ConfigError("Unable to read " + path);
  }
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

std::string
resolvePath(const std::string& file, const std::string& configPath)
{
  fs::path p(file);
  if (p.is_relative() && !configPath.empty()) {
    p = fs::path(configPath).parent_path() / p;
  }
  return p.generic_string();
}

namespace {

template<typename T>
void
getIf(const json& j, const char* key, T& out, const std::string& where)
{
  if (j.contains(key) && !j[key].is_null()) {
    try {
      out = j[key].get<T>();
    }
    catch (const json::exception&) {
      throw ConfigError(where + "'" + key + "' has the wrong type");
    }
  }
}

/// The first line of a file ("api-key-file")
std::string
secretFile(const json& j, const char* key, const std::string& path)
{
  if (!j.contains(key) || !j[key].is_string() || j[key].get<std::string>().empty()) {
    return "";
  }
  std::string text = readTextFile(resolvePath(j[key].get<std::string>(), path));
  return text.substr(0, text.find_first_of("\r\n"));
}

uint16_t
classOrType(const json& v, bool isClass, const std::string& what)
{
  if (v.is_number_unsigned() && (v.get<uint64_t>() <= 0xffff)) {
    return static_cast<uint16_t>(v.get<uint64_t>());
  }
  if (v.is_string()) {
    const std::string s = v.get<std::string>();
    if (!s.empty() && std::isalpha(static_cast<unsigned char>(s[0]))) {
      const int n = lookupToken(s, isClass);
      if (n < 0) {
        throw ConfigError(what + ": '" + s + "' is not a " + (isClass ? "class" : "type") + " token");
      }
      return static_cast<uint16_t>(n);
    }
    try {
      size_t used           = 0;
      const unsigned long n = std::stoul(s, &used, 0);
      if ((used == s.size()) && (n <= 0xffff)) {
        return static_cast<uint16_t>(n);
      }
    }
    catch (...) {
    }
  }
  throw ConfigError(what + " must be a " + std::string(isClass ? "class" : "type") + " number or token");
}

std::vector<std::string>
stringList(const json& v, const std::string& what)
{
  std::vector<std::string> out;
  if (v.is_string()) {
    out.push_back(v.get<std::string>());
  }
  else if (v.is_array()) {
    for (const auto& item : v) {
      if (!item.is_string()) {
        throw ConfigError(what + " must be a list of strings");
      }
      out.push_back(item.get<std::string>());
    }
  }
  else if (!v.is_null()) {
    throw ConfigError(what + " must be a string or a list of strings");
  }
  return out;
}

/// Data bytes: [1, 2, "0x03"] or "1,2,0x03"
std::vector<uint8_t>
dataBytes(const json& v, const std::string& what)
{
  std::vector<uint8_t> out;
  auto one = [&](const std::string& s) {
    size_t used           = 0;
    unsigned long n       = 0;
    const auto first      = s.find_first_not_of(" \t");
    const auto last       = s.find_last_not_of(" \t");
    const std::string v2  = (std::string::npos == first) ? "" : s.substr(first, last - first + 1);
    try {
      n = std::stoul(v2, &used, 0);
    }
    catch (...) {
      used = 0;
    }
    if (v2.empty() || (used != v2.size()) || (n > 0xff)) {
      throw ConfigError(what + ": '" + s + "' is not a byte");
    }
    out.push_back(static_cast<uint8_t>(n));
  };
  if (v.is_array()) {
    for (const auto& b : v) {
      if (b.is_number_unsigned() && (b.get<uint64_t>() <= 0xff)) {
        out.push_back(static_cast<uint8_t>(b.get<uint64_t>()));
      }
      else if (b.is_string()) {
        one(b.get<std::string>());
      }
      else {
        throw ConfigError(what + " must be bytes (0..255)");
      }
    }
  }
  else if (v.is_string()) {
    std::stringstream ss(v.get<std::string>());
    std::string item;
    while (std::getline(ss, item, ',')) {
      one(item);
    }
  }
  else if (!v.is_null()) {
    throw ConfigError(what + " must be a list of bytes");
  }
  if (out.size() > 512) {
    throw ConfigError(what + " has more than 512 bytes");
  }
  return out;
}

std::optional<int>
optionalInt(const json& m, const char* key, int lo, int hi, const std::string& where)
{
  if (!m.contains(key) || m[key].is_null()) {
    return std::nullopt;
  }
  if (!m[key].is_number_integer() || (m[key].get<int64_t>() < lo) || (m[key].get<int64_t>() > hi)) {
    throw ConfigError(where + "'" + key + "' must be " + std::to_string(lo) + ".." + std::to_string(hi));
  }
  return m[key].get<int>();
}

std::optional<double>
optionalNumber(const json& m, const char* key, const std::string& where)
{
  if (!m.contains(key) || m[key].is_null()) {
    return std::nullopt;
  }
  if (!m[key].is_number()) {
    throw ConfigError(where + "'" + key + "' must be a number");
  }
  return m[key].get<double>();
}

void
parseLogging(const json& j, LogSettings& ls)
{
  const std::string w = "logging: ";
  getIf(j, "console-enable", ls.consoleEnable, w);
  getIf(j, "console-level", ls.consoleLevel, w);
  getIf(j, "console-pattern", ls.consolePattern, w);
  getIf(j, "file-enable", ls.fileEnable, w);
  getIf(j, "file-level", ls.fileLevel, w);
  getIf(j, "file-pattern", ls.filePattern, w);
  getIf(j, "file-path", ls.filePath, w);
  getIf(j, "file-max-size", ls.fileMaxSize, w);
  getIf(j, "file-max-files", ls.fileMaxFiles, w);
  static const std::set<std::string> levels = { "trace", "debug", "info", "warning", "warn", "error", "critical", "off" };
  for (const auto* lvl : { &ls.consoleLevel, &ls.fileLevel }) {
    if (!levels.count(lower(*lvl))) {
      throw ConfigError("logging: '" + *lvl + "' is not a log level (trace, debug, info, warning, error, critical, off)");
    }
  }
}

void
parseLlm(const json& j, LlmSettings& s, const std::string& path)
{
  const std::string w = "llm: ";
  getIf(j, "api", s.api, w);
  getIf(j, "url", s.url, w);
  getIf(j, "model", s.model, w);
  getIf(j, "api-key", s.apiKey, w);
  const std::string key = secretFile(j, "api-key-file", path);
  if (!key.empty()) {
    s.apiKey = key;
  }
  getIf(j, "timeout", s.timeout, w);
  getIf(j, "temperature", s.temperature, w);
  getIf(j, "max-tokens", s.maxTokens, w);
  getIf(j, "context-size", s.contextSize, w);
  getIf(j, "json-mode", s.jsonMode, w);
  getIf(j, "tls-verify", s.tlsVerify, w);
  getIf(j, "keep-alive", s.keepAlive, w);
  s.api = lower(s.api);
  if (("ollama" != s.api) && ("openai" != s.api)) {
    throw ConfigError("llm: 'api' must be \"ollama\" or \"openai\" (llama-server, LM Studio, vLLM, LocalAI ...)");
  }
  if (("schema" != s.jsonMode) && ("object" != s.jsonMode) && ("none" != s.jsonMode)) {
    throw ConfigError("llm: 'json-mode' must be \"schema\", \"object\" or \"none\"");
  }
  while (!s.url.empty() && ('/' == s.url.back())) {
    s.url.pop_back();
  }
  if ((0 != s.url.rfind("http://", 0)) && (0 != s.url.rfind("https://", 0))) {
    throw ConfigError("llm: 'url' must start with http:// or https://");
  }
  if (s.model.empty()) {
    throw ConfigError("llm: 'model' is empty");
  }
  if ((s.timeout < 1) || (s.timeout > 3600)) {
    throw ConfigError("llm: 'timeout' must be 1..3600 seconds");
  }
}

void
parseHttp(const json& j, HttpSettings& s, const std::string& path)
{
  const std::string w = "http: ";
  getIf(j, "enable", s.enable, w);
  getIf(j, "listen", s.listen, w);
  getIf(j, "token", s.token, w);
  const std::string token = secretFile(j, "token-file", path);
  if (!token.empty()) {
    s.token = token;
  }
  getIf(j, "web-page", s.webPage, w);
  getIf(j, "cert-file", s.certFile, w);
  getIf(j, "key-file", s.keyFile, w);
  if (!s.certFile.empty()) {
    s.certFile = resolvePath(s.certFile, path);
  }
  if (!s.keyFile.empty()) {
    s.keyFile = resolvePath(s.keyFile, path);
  }
  if ((0 != s.listen.rfind("http://", 0)) && (0 != s.listen.rfind("https://", 0))) {
    throw ConfigError("http: 'listen' must be like http://127.0.0.1:8095");
  }
  if ((0 == s.listen.rfind("https://", 0)) && (s.certFile.empty() || s.keyFile.empty())) {
    throw ConfigError("http: https needs 'cert-file' and 'key-file'");
  }
}

Source
parseSource(const json& j, size_t n)
{
  Source s;
  const std::string w = "sources[" + std::to_string(n) + "]: ";
  if (!j.is_object()) {
    throw ConfigError(w + "must be an object");
  }
  getIf(j, "name", s.name, w);
  if (s.name.empty()) {
    throw ConfigError(w + "has no 'name'");
  }
  const std::string ws = "source '" + s.name + "': ";
  getIf(j, "description", s.description, ws);
  for (const auto& e : stringList(j.contains("events") ? j["events"] : (j.contains("event") ? j["event"] : json()),
                                  ws + "'events'")) {
    try {
      s.events.push_back(parseClassType(e));
    }
    catch (const ConfigError& e2) {
      throw ConfigError(ws + e2.what());
    }
  }
  if (j.contains("guid")) {
    try {
      s.guid = parseGuidPattern(j["guid"].is_string() ? j["guid"].get<std::string>() : "");
    }
    catch (const ConfigError& e2) {
      throw ConfigError(ws + e2.what());
    }
  }
  s.sensorIndex = optionalInt(j, "sensor-index", 0, 255, ws);
  s.zone        = optionalInt(j, "zone", 0, 255, ws);
  s.subzone     = optionalInt(j, "subzone", 0, 255, ws);
  if (j.contains("states")) {
    if (!j["states"].is_object()) {
      throw ConfigError(ws + "'states' must be an object like {\"VSCP_TYPE_INFORMATION_OPENED\": \"open\"}");
    }
    for (auto it = j["states"].begin(); it != j["states"].end(); ++it) {
      if (!it.value().is_string()) {
        throw ConfigError(ws + "'states' values must be words");
      }
      int t = -1;
      if (std::isalpha(static_cast<unsigned char>(it.key()[0]))) {
        t = lookupToken(it.key(), false);
      }
      else {
        try {
          t = std::stoi(it.key(), nullptr, 0);
        }
        catch (...) {
          t = -1;
        }
      }
      if ((t < 0) || (t > 0xffff)) {
        throw ConfigError(ws + "'states': '" + it.key() + "' is not a type token or number");
      }
      s.states[t] = it.value().get<std::string>();
    }
  }
  getIf(j, "unit", s.unit, ws);
  getIf(j, "decimals", s.decimals, ws);
  if (j.contains("normal")) {
    s.normalMin = optionalNumber(j["normal"], "min", ws + "normal: ");
    s.normalMax = optionalNumber(j["normal"], "max", ws + "normal: ");
  }
  getIf(j, "expect-every", s.expectEvery, ws);
  return s;
}

Action
parseAction(const json& j, size_t n)
{
  Action a;
  const std::string w = "actions[" + std::to_string(n) + "]: ";
  if (!j.is_object()) {
    throw ConfigError(w + "must be an object");
  }
  getIf(j, "name", a.name, w);
  if (a.name.empty()) {
    throw ConfigError(w + "has no 'name'");
  }
  const std::string wa = "action '" + a.name + "': ";
  getIf(j, "description", a.description, wa);
  if (j.contains("event") && j["event"].is_string()) {
    ClassType ct;
    try {
      ct = parseClassType(j["event"].get<std::string>());
    }
    catch (const ConfigError& e) {
      throw ConfigError(wa + e.what());
    }
    if ((ct.vscpClass < 0) || (ct.vscpType < 0)) {
      throw ConfigError(wa + "'event' must name a class and a type (no *)");
    }
    a.vscpClass = static_cast<uint16_t>(ct.vscpClass);
    a.vscpType  = static_cast<uint16_t>(ct.vscpType);
  }
  else if (j.contains("class") && j.contains("type")) {
    a.vscpClass = classOrType(j["class"], true, wa + "'class'");
    a.vscpType  = classOrType(j["type"], false, wa + "'type'");
  }
  else {
    throw ConfigError(wa + "needs 'event' (\"VSCP_CLASS1_CONTROL:VSCP_TYPE_CONTROL_TURNON\")");
  }
  if (j.contains("guid") && j["guid"].is_string() && !j["guid"].get<std::string>().empty() &&
      ("-" != j["guid"].get<std::string>())) {
    GuidPattern g;
    try {
      g = parseGuidPattern(j["guid"].get<std::string>());
    }
    catch (const ConfigError& e) {
      throw ConfigError(wa + e.what());
    }
    for (int i = 0; i < 16; i++) {
      if (0xff != g.mask[i]) {
        throw ConfigError(wa + "'guid' can not have * bytes");
      }
    }
    std::memcpy(a.guid, g.guid, 16);
    a.hasGuid = true;
  }
  if (j.contains("data")) {
    a.data = dataBytes(j["data"], wa + "'data'");
  }
  if (j.contains("params")) {
    if (!j["params"].is_array()) {
      throw ConfigError(wa + "'params' must be a list");
    }
    for (const auto& pj : j["params"]) {
      ActionParam p;
      getIf(pj, "name", p.name, wa);
      if (p.name.empty()) {
        throw ConfigError(wa + "a parameter has no 'name'");
      }
      const std::string wp = wa + "parameter '" + p.name + "': ";
      getIf(pj, "description", p.description, wp);
      getIf(pj, "byte", p.byte, wp);
      getIf(pj, "min", p.min, wp);
      getIf(pj, "max", p.max, wp);
      getIf(pj, "scale", p.scale, wp);
      p.defaultValue = optionalNumber(pj, "default", wp);
      if (p.byte > 511) {
        throw ConfigError(wp + "'byte' must be 0..511");
      }
      if (!(p.min <= p.max) || (std::lround(p.min * p.scale) < 0) || (std::lround(p.max * p.scale) > 255)) {
        throw ConfigError(wp + "min * scale and max * scale must be bytes (0..255), min <= max");
      }
      if (a.data.size() <= p.byte) {
        a.data.resize(p.byte + 1, 0);
      }
      a.params.push_back(p);
    }
  }
  getIf(j, "confirm", a.confirm, wa);
  int prio = a.priority;
  getIf(j, "priority", prio, wa);
  if ((prio < 0) || (prio > 7)) {
    throw ConfigError(wa + "'priority' must be 0..7");
  }
  a.priority = static_cast<uint8_t>(prio);
  return a;
}

} // namespace

DriverConfig
parseConfig(const std::string& jsonText, const std::string& path)
{
  json j;
  try {
    j = json::parse(jsonText, nullptr, true, true); // Comments allowed
  }
  catch (const json::parse_error& e) {
    throw ConfigError(std::string("Not valid JSON: ") + e.what());
  }
  if (!j.is_object()) {
    throw ConfigError("The configuration must be a JSON object");
  }
  DriverConfig cfg;
  cfg.path = path;
  getIf(j, "debug", cfg.debug, "");
  if (j.contains("logging")) {
    parseLogging(j["logging"], cfg.logging);
  }
  if (j.contains("llm")) {
    parseLlm(j["llm"], cfg.llm, path);
  }
  if (j.contains("http")) {
    parseHttp(j["http"], cfg.http, path);
  }
  if (j.contains("site") && j["site"].is_array()) { // Lines
    for (const auto& l : stringList(j["site"], "'site'")) {
      cfg.site += l + "\n";
    }
  }
  else {
    getIf(j, "site", cfg.site, "");
  }
  getIf(j, "language", cfg.language, "");
  if (j.contains("instructions") && j["instructions"].is_array()) {
    for (const auto& l : stringList(j["instructions"], "'instructions'")) {
      cfg.instructions += l + "\n";
    }
  }
  else {
    getIf(j, "instructions", cfg.instructions, "");
  }
  if (j.contains("nodes")) {
    if (!j["nodes"].is_object()) {
      throw ConfigError("'nodes' must be an object: GUID -> name");
    }
    for (auto it = j["nodes"].begin(); it != j["nodes"].end(); ++it) {
      const GuidPattern g = parseGuidPattern(it.key());
      if (!it.value().is_string()) {
        throw ConfigError("'nodes': the name of " + it.key() + " must be a string");
      }
      cfg.nodes[guidToString(g.guid)] = it.value().get<std::string>();
    }
  }
  std::set<std::string> names;
  if (j.contains("sources")) {
    if (!j["sources"].is_array()) {
      throw ConfigError("'sources' must be a list");
    }
    for (size_t i = 0; i < j["sources"].size(); i++) {
      Source s = parseSource(j["sources"][i], i);
      if (!names.insert(lower(s.name)).second) {
        throw ConfigError("Two sources are named '" + s.name + "'");
      }
      cfg.sources.push_back(std::move(s));
    }
  }
  names.clear();
  if (j.contains("actions")) {
    if (!j["actions"].is_array()) {
      throw ConfigError("'actions' must be a list");
    }
    for (size_t i = 0; i < j["actions"].size(); i++) {
      Action a = parseAction(j["actions"][i], i);
      if (!names.insert(lower(a.name)).second) {
        throw ConfigError("Two actions are named '" + a.name + "'");
      }
      cfg.actions.push_back(std::move(a));
    }
  }
  if (j.contains("commands")) {
    const json& c       = j["commands"];
    const std::string w = "commands: ";
    getIf(c, "enable", cfg.commands.enable, w);
    getIf(c, "confirm", cfg.commands.confirm, w);
    getIf(c, "max-actions", cfg.commands.maxActions, w);
    getIf(c, "confirm-time", cfg.commands.confirmTime, w);
  }
  if (j.contains("rules")) {
    const json& r       = j["rules"];
    const std::string w = "rules: ";
    getIf(r, "enable", cfg.rules.enable, w);
    getIf(r, "file", cfg.rules.file, w);
    getIf(r, "auto-enable", cfg.rules.autoEnable, w);
    getIf(r, "max-rules", cfg.rules.maxRules, w);
    getIf(r, "default-cooldown", cfg.rules.defaultCooldown, w);
    if (!cfg.rules.file.empty()) {
      cfg.rules.file = resolvePath(cfg.rules.file, path);
    }
  }
  if (j.contains("reports")) {
    const json& r       = j["reports"];
    const std::string w = "reports: ";
    ReportSettings& rs  = cfg.reports;
    getIf(r, "enable", rs.enable, w);
    getIf(r, "interval", rs.interval, w);
    for (const auto& t : stringList(r.contains("at") ? r["at"] : json(), "reports: 'at'")) {
      rs.at.push_back(parseTimeOfDay(t, "reports: 'at'"));
    }
    getIf(r, "window", rs.window, w);
    getIf(r, "use-llm", rs.useLlm, w);
    if (r.contains("instructions") && r["instructions"].is_array()) {
      for (const auto& l : stringList(r["instructions"], w + "'instructions'")) {
        rs.instructions += l + "\n";
      }
    }
    else {
      getIf(r, "instructions", rs.instructions, w);
    }
    getIf(r, "keep", rs.keep, w);
    if (r.contains("webhook")) {
      const json& wh = r["webhook"];
      getIf(wh, "url", rs.webhookUrl, w + "webhook: ");
      rs.webhookHeaders = stringList(wh.contains("headers") ? wh["headers"] : json(), w + "webhook: 'headers'");
      getIf(wh, "format", rs.webhookFormat, w + "webhook: ");
      if (("json" != rs.webhookFormat) && ("text" != rs.webhookFormat)) {
        throw ConfigError("reports: webhook 'format' must be \"json\" or \"text\"");
      }
      const std::string bearer = secretFile(wh, "token-file", path);
      if (!bearer.empty()) {
        rs.webhookHeaders.push_back("Authorization: Bearer " + bearer);
      }
    }
    if (r.contains("alarm-event")) {
      const json& a = r["alarm-event"];
      if (a.is_boolean()) {
        rs.alarmEvent = a.get<bool>();
      }
      else if (a.is_object()) {
        rs.alarmEvent = true;
        getIf(a, "enable", rs.alarmEvent, w);
        rs.alarmIndex   = static_cast<uint8_t>(optionalInt(a, "index", 0, 255, w).value_or(0));
        rs.alarmZone    = static_cast<uint8_t>(optionalInt(a, "zone", 0, 255, w).value_or(0));
        rs.alarmSubzone = static_cast<uint8_t>(optionalInt(a, "subzone", 0, 255, w).value_or(0));
      }
    }
    if (rs.enable && (0 == rs.interval) && rs.at.empty()) {
      throw ConfigError("reports: set 'interval' (seconds) or 'at' (times of day)");
    }
    if (rs.interval && (rs.interval < 60)) {
      throw ConfigError("reports: 'interval' must be at least 60 seconds");
    }
  }
  getIf(j, "unnamed-sources", cfg.unnamedSources, "");
  getIf(j, "max-unnamed", cfg.maxUnnamed, "");
  getIf(j, "history-size", cfg.historySize, "");
  getIf(j, "history-age", cfg.historyAge, "");
  getIf(j, "queue-size", cfg.queueSize, "");
  getIf(j, "stats-interval", cfg.statsInterval, "");
  return cfg;
}

DriverConfig
loadConfig(const std::string& path)
{
  return parseConfig(readTextFile(path), path);
}

} // namespace vscpllm
