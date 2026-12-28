// rules.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#include "rules.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

using json   = nlohmann::json;
namespace fs = std::filesystem;

namespace vscpllm {

namespace {

std::string
lower(std::string s)
{
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

const char* const kDays[] = { "sun", "mon", "tue", "wed", "thu", "fri", "sat" };

uint8_t
parseDays(const json& v)
{
  if (v.is_null()) {
    return 0x7f;
  }
  std::vector<std::string> list;
  if (v.is_string()) {
    list.push_back(v.get<std::string>());
  }
  else if (v.is_array()) {
    for (const auto& d : v) {
      if (!d.is_string()) {
        throw ConfigError("'days' must be names of days");
      }
      list.push_back(d.get<std::string>());
    }
  }
  else {
    throw ConfigError("'days' must be a list like [\"mon\", \"tue\"]");
  }
  uint8_t mask = 0;
  for (auto d : list) {
    d = lower(d);
    // Times of day are not days: a model writes "every night" or "night"
    // here for a rule that runs each night
    if (("every day" == d) || ("all" == d) || ("daily" == d) || ("every night" == d) || ("nightly" == d) ||
        ("night" == d) || ("nights" == d) || ("evening" == d) || ("evenings" == d) || ("morning" == d) ||
        ("mornings" == d) || ("afternoon" == d) || ("every evening" == d) || ("every morning" == d)) {
      mask |= 0x7f;
      continue;
    }
    if (("weekdays" == d) || ("weekday" == d)) {
      mask |= 0x3e;
      continue;
    }
    if (("weekend" == d) || ("weekends" == d)) {
      mask |= 0x41;
      continue;
    }
    bool found = false;
    for (int i = 0; i < 7; i++) {
      if (0 == d.rfind(kDays[i], 0)) {
        mask |= static_cast<uint8_t>(1 << i);
        found = true;
      }
    }
    if (!found) {
      throw ConfigError("'" + d + "' is not a day (mon, tue, wed, thu, fri, sat, sun, weekdays, weekend)");
    }
  }
  return mask ? mask : 0x7f;
}

std::optional<double>
numberOf(const json& j, const char* key, const std::string& where)
{
  if (!j.contains(key) || j[key].is_null()) {
    return std::nullopt;
  }
  if (j[key].is_number()) {
    return j[key].get<double>();
  }
  if (j[key].is_string()) {
    try {
      return std::stod(j[key].get<std::string>());
    }
    catch (...) {
    }
  }
  throw ConfigError(where + "'" + key + "' must be a number");
}

std::string
number(double v)
{
  std::ostringstream os;
  os << v;
  return os.str();
}

} // namespace

nlohmann::ordered_json
ruleSchema(const DriverConfig& cfg)
{
  // Built from the configuration: the server then only lets the model write
  // source names, state words, days and action names that exist. Small
  // models get much better with this than with a list in the prompt only.
  using ojson = nlohmann::ordered_json;
  ojson tests = ojson::array();
  ojson valueSources = ojson::array();
  for (const auto& s : cfg.sources) {
    if (s.states.empty()) {
      valueSources.push_back(s.name);
      continue;
    }
    ojson words = ojson::array();
    for (const auto& kv : s.states) {
      if (std::find(words.begin(), words.end(), kv.second) == words.end()) {
        words.push_back(kv.second);
      }
    }
    tests.push_back({ { "type", "object" },
                      { "properties",
                        { { "source", { { "type", "string" }, { "enum", ojson::array({ s.name }) } } },
                          { "state", { { "type", "string" }, { "enum", words } } } } },
                      { "required", ojson::array({ "source", "state" }) } });
  }
  if (!valueSources.empty()) {
    tests.push_back({ { "type", "object" },
                      { "properties",
                        { { "source", { { "type", "string" }, { "enum", valueSources } } },
                          { "above", { { "type", "number" } } },
                          { "below", { { "type", "number" } } } } },
                      { "required", ojson::array({ "source" }) } });
  }
  ojson test;
  if (tests.empty()) {
    test = { { "type", "object" },
             { "properties", { { "source", { { "type", "string" } } } } },
             { "required", ojson::array({ "source" }) } };
  }
  else if (1 == tests.size()) {
    test = tests[0];
  }
  else {
    test = { { "anyOf", tests } };
  }
  ojson days = ojson::array({ "every day", "weekdays", "weekend" });
  for (const char* d : kDays) {
    days.push_back(d);
  }
  return {
    { "type", "object" },
    { "properties",
      {
        { "name", { { "type", "string" } } },
        { "when", test },
        { "at", { { "type", "string" } } },
        { "only-if", { { "type", "array" }, { "items", test } } },
        { "after", { { "type", "string" } } },
        { "before", { { "type", "string" } } },
        { "days", { { "type", "array" }, { "items", { { "type", "string" }, { "enum", days } } } } },
        { "cooldown", { { "type", "integer" } } },
        { "then", { { "type", "array" }, { "items", actionCallSchema(cfg.actions) } } },
      } },
    { "required", ojson::array({ "name", "then" }) },
  };
}

std::string
ruleFormatText(void)
{
  return "A rule is JSON:\n"
         "{\"name\": short name,\n"
         " \"when\": {\"source\": a source name, and at most one of \"state\": a state word, \"above\": number, "
         "\"below\": number; none of them: any event of the source},\n"
         " or instead of \"when\": \"at\": \"HH:MM\" to run every day at that time,\n"
         " \"only-if\": [tests like \"when\" of other sources, all must be true now] (optional),\n"
         " \"after\": \"HH:MM\", \"before\": \"HH:MM\" (optional, local time; after 22:00 before 06:00 is the night),\n"
         " \"days\": [\"mon\", ..., \"sun\"] or [\"weekdays\"] or [\"weekend\"] (optional),\n"
         " \"cooldown\": least seconds between two firings (optional),\n"
         " \"then\": [{\"name\": an action name, \"params\": {...}}]}\n"
         "\"above\" fires when the value goes above the number, \"below\" when it goes below, \"state\" when the "
         "source gets that state. \"state\" is one of the source's state words, nothing more: a time of day goes in "
         "\"after\" and \"before\".\n";
}

Rules::Rules(const DriverConfig& cfg)
  : m_cfg(cfg)
{
}

Rule
Rules::parse(const json& j, const State& state) const
{
  if (!j.is_object()) {
    throw ConfigError("A rule must be a JSON object");
  }
  Rule r;
  r.cooldown = m_cfg.rules.defaultCooldown;
  if (j.contains("id") && j["id"].is_string()) {
    r.id = j["id"].get<std::string>();
  }
  if (j.contains("name") && j["name"].is_string()) {
    r.name = j["name"].get<std::string>();
  }
  if (j.contains("text") && j["text"].is_string()) {
    r.text = j["text"].get<std::string>();
  }
  if (j.contains("enabled") && j["enabled"].is_boolean()) {
    r.enabled = j["enabled"].get<bool>();
  }
  auto test = [&](const json& t, const std::string& where) {
    Test out;
    if (!t.is_object() || !t.contains("source") || !t["source"].is_string()) {
      throw ConfigError(where + "needs a \"source\"");
    }
    out.source = t["source"].get<std::string>();
    const auto s = state.resolve(out.source);
    if (!s) {
      std::string known;
      for (const auto& n : state.names()) {
        known += (known.empty() ? "" : ", ") + n;
      }
      throw ConfigError(where + "there is no source '" + out.source + "' (there are: " + known + ")");
    }
    if (s->source < 0) {
      // Unnamed sources come and go with the events: a rule on one could not
      // be loaded at the next start
      throw ConfigError(where + "'" + out.source + "' has no name in the configuration; rules use the named sources");
    }
    out.source = s->name;
    if (t.contains("state") && t["state"].is_string() && !t["state"].get<std::string>().empty()) {
      out.state = t["state"].get<std::string>();
    }
    out.above = numberOf(t, "above", where);
    out.below = numberOf(t, "below", where);
    if ((out.above || out.below) && (s->source >= 0) && !m_cfg.sources[static_cast<size_t>(s->source)].states.empty()) {
      std::string words;
      for (const auto& kv : m_cfg.sources[static_cast<size_t>(s->source)].states) {
        words += (words.empty() ? "" : ", ") + kv.second;
      }
      throw ConfigError(where + "'" + out.source + "' has states (" + words + "), not values: use \"state\", not " +
                        "\"above\" or \"below\". A time of day goes in \"after\" and \"before\" as \"HH:MM\"");
    }
    if ((out.state ? 1 : 0) + (out.above ? 1 : 0) + (out.below ? 1 : 0) > 1) {
      throw ConfigError(where + "use only one of \"state\", \"above\" and \"below\"");
    }
    if (out.state && (s->source >= 0)) {
      // A named source with its own state words: the word must be one of them
      const Source& src = m_cfg.sources[static_cast<size_t>(s->source)];
      if (!src.states.empty()) {
        bool ok = false;
        std::string words;
        for (const auto& kv : src.states) {
          words += (words.empty() ? "" : ", ") + kv.second;
          ok = ok || (lower(kv.second) == lower(*out.state));
        }
        if (!ok) {
          throw ConfigError(where + "'" + out.source + "' has no state '" + *out.state + "' (it has: " + words + ")");
        }
      }
    }
    return out;
  };
  if (j.contains("at") && j["at"].is_string() && !j["at"].get<std::string>().empty()) {
    r.at = parseTimeOfDay(j["at"].get<std::string>(), "at");
  }
  const bool hasWhen = j.contains("when") && j["when"].is_object() && j["when"].contains("source") &&
                       j["when"]["source"].is_string() && !j["when"]["source"].get<std::string>().empty();
  if ((r.at < 0) && !hasWhen) {
    throw ConfigError("A rule needs \"when\" (a source) or \"at\" (a time of day)");
  }
  if ((r.at >= 0) && hasWhen) {
    throw ConfigError("A rule has \"when\" or \"at\", not both (use \"only-if\" to test a source at a time)");
  }
  if (hasWhen) {
    r.when = test(j["when"], "when: ");
  }
  if (j.contains("only-if") && !j["only-if"].is_null()) {
    if (!j["only-if"].is_array()) {
      throw ConfigError("\"only-if\" must be a list");
    }
    for (const auto& t : j["only-if"]) {
      Test o = test(t, "only-if: ");
      if (!o.state && !o.above && !o.below) {
        throw ConfigError("only-if: '" + o.source + "' needs \"state\", \"above\" or \"below\"");
      }
      r.onlyIf.push_back(o);
    }
  }
  const json& tm = (j.contains("time") && j["time"].is_object()) ? j["time"] : j;
  for (const char* key : { "after", "before" }) {
    if (tm.contains(key) && tm[key].is_string() && !tm[key].get<std::string>().empty()) {
      (0 == std::strcmp(key, "after") ? r.after : r.before) = parseTimeOfDay(tm[key].get<std::string>(), key);
    }
  }
  if (j.contains("days")) {
    r.days = parseDays(j["days"]);
  }
  if (j.contains("cooldown") && j["cooldown"].is_number()) {
    const double c = j["cooldown"].get<double>();
    if ((c < 0) || (c > 7 * 86400)) {
      throw ConfigError("\"cooldown\" must be 0..604800 seconds");
    }
    r.cooldown = static_cast<uint32_t>(c);
  }
  if (!j.contains("then") || !j["then"].is_array() || j["then"].empty()) {
    throw ConfigError("A rule needs \"then\": a list of actions");
  }
  static const uint8_t noGuid[16] = { 0 };
  for (const auto& a : j["then"]) {
    ActionCall c = parseCall(a);
    buildEvent(m_cfg.actions, c, noGuid); // Throws when the action or a parameter is wrong
    c.name = findAction(m_cfg.actions, c.name)->name;
    r.then.push_back(c);
  }
  if (r.then.size() > 10) {
    throw ConfigError("A rule can have at most 10 actions");
  }
  if (r.name.empty()) {
    r.name = ((r.at >= 0) ? timeOfDayText(r.at) : r.when.source) + " -> " + r.then.front().name;
  }
  if (j.contains("created") && j["created"].is_number_integer()) {
    r.created = static_cast<time_t>(j["created"].get<int64_t>());
  }
  if (j.contains("fired") && j["fired"].is_number_unsigned()) {
    r.fired = j["fired"].get<uint64_t>();
  }
  return r;
}

std::string
Rules::add(Rule r)
{
  std::lock_guard<std::mutex> lk(m_mutex);
  if (m_rules.size() >= m_cfg.rules.maxRules) {
    throw ConfigError("There are " + std::to_string(m_rules.size()) + " rules, the most there may be (rules.max-rules)");
  }
  if (r.id.empty() || std::any_of(m_rules.begin(), m_rules.end(), [&](const Rule& o) { return o.id == r.id; })) {
    r.id = "r" + std::to_string(m_nextId++);
  }
  if (0 == r.created) {
    r.created = std::time(nullptr);
  }
  const std::string id = r.id;
  m_rules.push_back(std::move(r));
  saveLocked();
  return id;
}

bool
Rules::remove(const std::string& id)
{
  std::lock_guard<std::mutex> lk(m_mutex);
  const auto it = std::find_if(m_rules.begin(), m_rules.end(), [&](const Rule& r) { return r.id == id; });
  if (it == m_rules.end()) {
    return false;
  }
  m_rules.erase(it);
  saveLocked();
  return true;
}

bool
Rules::enable(const std::string& id, bool on)
{
  std::lock_guard<std::mutex> lk(m_mutex);
  for (auto& r : m_rules) {
    if (r.id == id) {
      r.enabled = on;
      saveLocked();
      return true;
    }
  }
  return false;
}

std::optional<Rule>
Rules::get(const std::string& id) const
{
  std::lock_guard<std::mutex> lk(m_mutex);
  for (const auto& r : m_rules) {
    if (r.id == id) {
      return r;
    }
  }
  return std::nullopt;
}

std::vector<Rule>
Rules::list(void) const
{
  std::lock_guard<std::mutex> lk(m_mutex);
  return m_rules;
}

bool
Rules::timeOk(const Rule& r, time_t now) const
{
  struct tm lt {};
#ifdef _WIN32
  localtime_s(&lt, &now);
#else
  localtime_r(&now, &lt);
#endif
  const int minute = lt.tm_hour * 60 + lt.tm_min;
  if (r.after >= 0 && r.before >= 0) {
    if (r.after <= r.before) {
      if ((minute < r.after) || (minute >= r.before)) {
        return false;
      }
    }
    else if ((minute < r.after) && (minute >= r.before)) { // Over midnight
      return false;
    }
  }
  else if ((r.after >= 0) && (minute < r.after)) {
    return false;
  }
  else if ((r.before >= 0) && (minute >= r.before)) {
    return false;
  }
  // A night window (22:00-06:00) belongs to the day it starts on
  int wday = lt.tm_wday;
  if ((r.after >= 0) && (r.before >= 0) && (r.after > r.before) && (minute < r.before)) {
    wday = (wday + 6) % 7;
  }
  return 0 != (r.days & (1 << wday));
}

bool
Rules::testOk(const Test& t, const State& state) const
{
  const auto s = state.find(t.source);
  if (!s || (0 == s->count)) {
    return false;
  }
  if (t.state) {
    return !s->measurement && (lower(s->state) == lower(*t.state));
  }
  if (t.above) {
    return s->measurement && (s->value > *t.above);
  }
  if (t.below) {
    return s->measurement && (s->value < *t.below);
  }
  return true;
}

std::vector<Rules::Firing>
Rules::onChanges(const std::vector<Change>& changes, const State& state, time_t now)
{
  std::vector<Firing> out;
  std::lock_guard<std::mutex> lk(m_mutex);
  bool changed = false;
  for (auto& r : m_rules) {
    if (!r.enabled) {
      continue;
    }
    if (r.at >= 0) {
      continue;
    }
    for (const auto& c : changes) {
      if (lower(c.name) != lower(r.when.source)) {
        continue;
      }
      bool hit = false;
      if (r.when.state) {
        hit = !c.measurement && (lower(c.state) == lower(*r.when.state)) && (lower(c.stateBefore) != lower(*r.when.state));
      }
      else if (r.when.above) {
        hit = c.measurement && (c.value > *r.when.above) && (!c.hadValue || (c.before <= *r.when.above));
      }
      else if (r.when.below) {
        hit = c.measurement && (c.value < *r.when.below) && (!c.hadValue || (c.before >= *r.when.below));
      }
      else {
        hit = true;
      }
      if (!hit || !timeOk(r, now)) {
        continue;
      }
      if (!std::all_of(r.onlyIf.begin(), r.onlyIf.end(), [&](const Test& t) { return testOk(t, state); })) {
        continue;
      }
      if (r.lastFired && (now - r.lastFired < static_cast<time_t>(r.cooldown))) {
        continue;
      }
      r.lastFired = now;
      r.fired++;
      changed = true;
      out.push_back(Firing{ r.name, r.id, r.then });
      break;
    }
  }
  (void)changed; // Counters are saved with the next change of the rules
  return out;
}

std::vector<Rules::Firing>
Rules::onTick(const State& state, time_t now)
{
  std::vector<Firing> out;
  struct tm lt {};
#ifdef _WIN32
  localtime_s(&lt, &now);
#else
  localtime_r(&now, &lt);
#endif
  const int minute = lt.tm_hour * 60 + lt.tm_min;
  std::lock_guard<std::mutex> lk(m_mutex);
  if (minute == m_lastTickMinute) {
    return out;
  }
  m_lastTickMinute = minute;
  for (auto& r : m_rules) {
    if (!r.enabled || (r.at != minute) || !(r.days & (1 << lt.tm_wday))) {
      continue;
    }
    if (!std::all_of(r.onlyIf.begin(), r.onlyIf.end(), [&](const Test& t) { return testOk(t, state); })) {
      continue;
    }
    if (r.lastFired && (now - r.lastFired < 60)) {
      continue;
    }
    r.lastFired = now;
    r.fired++;
    out.push_back(Firing{ r.name, r.id, r.then });
  }
  return out;
}

json
Rules::toJson(const Rule& r)
{
  auto test = [](const Test& t) {
    json j = { { "source", t.source } };
    if (t.state) {
      j["state"] = *t.state;
    }
    if (t.above) {
      j["above"] = *t.above;
    }
    if (t.below) {
      j["below"] = *t.below;
    }
    return j;
  };
  json j = { { "id", r.id }, { "name", r.name }, { "enabled", r.enabled } };
  if (r.at >= 0) {
    j["at"] = timeOfDayText(r.at);
  }
  else {
    j["when"] = test(r.when);
  }
  if (!r.text.empty()) {
    j["text"] = r.text;
  }
  if (!r.onlyIf.empty()) {
    j["only-if"] = json::array();
    for (const auto& t : r.onlyIf) {
      j["only-if"].push_back(test(t));
    }
  }
  if (r.after >= 0) {
    j["after"] = timeOfDayText(r.after);
  }
  if (r.before >= 0) {
    j["before"] = timeOfDayText(r.before);
  }
  if (0x7f != r.days) {
    j["days"] = json::array();
    for (int i = 0; i < 7; i++) {
      if (r.days & (1 << i)) {
        j["days"].push_back(kDays[i]);
      }
    }
  }
  j["cooldown"] = r.cooldown;
  j["then"]     = json::array();
  for (const auto& c : r.then) {
    j["then"].push_back(callToJson(c));
  }
  j["created"] = static_cast<int64_t>(r.created);
  j["fired"]   = r.fired;
  if (r.lastFired) {
    j["last-fired"] = static_cast<int64_t>(r.lastFired);
  }
  return j;
}

std::string
Rules::describe(const Rule& r)
{
  auto test = [](const Test& t) {
    if (t.state) {
      return t.source + " is " + *t.state;
    }
    if (t.above) {
      return t.source + " goes above " + number(*t.above);
    }
    if (t.below) {
      return t.source + " goes below " + number(*t.below);
    }
    return "an event of " + t.source;
  };
  std::string s = (r.at >= 0) ? "At " + timeOfDayText(r.at) : "When " + test(r.when);
  for (const auto& t : r.onlyIf) {
    std::string tt = test(t);
    const auto pos = tt.find("goes ");
    if (std::string::npos != pos) {
      tt.replace(pos, 5, "is ");
    }
    s += ", if " + tt;
  }
  if (r.after >= 0) {
    s += ", after " + timeOfDayText(r.after);
  }
  if (r.before >= 0) {
    s += ", before " + timeOfDayText(r.before);
  }
  if (0x7f != r.days) {
    s += ", on";
    for (int i = 0; i < 7; i++) {
      if (r.days & (1 << i)) {
        s += std::string(" ") + kDays[i];
      }
    }
  }
  s += ": ";
  for (size_t i = 0; i < r.then.size(); i++) {
    s += (i ? ", " : "") + callText(r.then[i]);
  }
  return s;
}

void
Rules::load(void)
{
  if (m_cfg.rules.file.empty() || !fs::exists(m_cfg.rules.file)) {
    return;
  }
  json j;
  try {
    j = json::parse(readTextFile(m_cfg.rules.file), nullptr, true, true);
  }
  catch (const json::exception& e) {
    throw ConfigError("The rules file " + m_cfg.rules.file + " is not valid JSON: " + e.what());
  }
  if (j.is_object() && j.contains("rules")) {
    j = j["rules"];
  }
  if (!j.is_array()) {
    throw ConfigError("The rules file " + m_cfg.rules.file + " must hold a list of rules");
  }
  // The sources are needed to check the rules: a State with no events
  State empty(m_cfg);
  std::lock_guard<std::mutex> lk(m_mutex);
  m_rules.clear();
  for (size_t i = 0; i < j.size(); i++) {
    try {
      Rule r = parse(j[i], empty);
      if (r.id.empty()) {
        r.id = "r" + std::to_string(m_nextId++);
      }
      if ((r.id.size() > 1) && ('r' == r.id[0])) {
        try {
          m_nextId = std::max<uint64_t>(m_nextId, std::stoull(r.id.substr(1)) + 1);
        }
        catch (...) {
        }
      }
      m_rules.push_back(r);
    }
    catch (const ConfigError& e) {
      throw ConfigError("The rules file " + m_cfg.rules.file + ", rule " + std::to_string(i + 1) + ": " + e.what());
    }
  }
}

void
Rules::save(void) const
{
  std::lock_guard<std::mutex> lk(m_mutex);
  saveLocked();
}

void
Rules::saveLocked(void) const
{
  if (m_cfg.rules.file.empty()) {
    return;
  }
  json j = json::array();
  for (const auto& r : m_rules) {
    j.push_back(toJson(r));
  }
  const std::string tmp = m_cfg.rules.file + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    if (!f) {
      throw ConfigError("Unable to write " + tmp);
    }
    f << j.dump(2) << "\n";
  }
  std::error_code ec;
  fs::rename(tmp, m_cfg.rules.file, ec);
  if (ec) {
    throw ConfigError("Unable to write " + m_cfg.rules.file + ": " + ec.message());
  }
}

} // namespace vscpllm
