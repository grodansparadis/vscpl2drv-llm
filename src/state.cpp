// state.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#include "state.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

using json = nlohmann::json;

namespace vscpllm {

namespace {

std::string
lower(std::string s)
{
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

/// "3 min ago"
std::string
ageText(time_t now, time_t t)
{
  const long long s = std::max<long long>(0, static_cast<long long>(now - t));
  char buf[48];
  if (s < 90) {
    std::snprintf(buf, sizeof(buf), "%lld s ago", s);
  }
  else if (s < 90 * 60) {
    std::snprintf(buf, sizeof(buf), "%lld min ago", (s + 30) / 60);
  }
  else if (s < 36 * 3600) {
    std::snprintf(buf, sizeof(buf), "%.1f h ago", static_cast<double>(s) / 3600.0);
  }
  else {
    std::snprintf(buf, sizeof(buf), "%.1f days ago", static_cast<double>(s) / 86400.0);
  }
  return buf;
}

bool
isMeasurementClass(uint16_t c)
{
  return (10 == c) || (60 == c) || (65 == c) || (70 == c) || (85 == c) || (1040 == c) || (1060 == c) ||
         ((c >= 512) && (c < 1024) && isMeasurementClass(static_cast<uint16_t>(c - 512)));
}

} // namespace

std::string
unitText(uint16_t vscpClass, uint16_t vscpType, int unit)
{
  if (!isMeasurementClass(vscpClass)) {
    return "";
  }
  static const std::map<int, std::vector<const char*>> units = {
    { 2, { "m" } },                      // Length
    { 5, { "A" } },                      // Electric current
    { 6, { "K", "°C", "°F" } },          // Temperature
    { 9, { "Hz" } },                     // Frequency
    { 12, { "Pa", "bar", "psi" } },      // Pressure
    { 13, { "J", "kWh", "Wh" } },        // Energy
    { 14, { "W" } },                     // Power
    { 16, { "V" } },                     // Electrical potential
    { 25, { "lx" } },                    // Illuminance
    { 28, { "m³", "l", "dm³" } },        // Volume
    { 32, { "m/s", "km/h", "mph" } },    // Speed
    { 35, { "%RH" } },                   // Humidity
    { 36, { "m³/s", "l/s" } },           // Flow
    { 49, { "K", "°C", "°F" } },         // Dew point
  };
  const auto it = units.find(vscpType);
  if ((it != units.end()) && (unit >= 0) && (static_cast<size_t>(unit) < it->second.size())) {
    return it->second[static_cast<size_t>(unit)];
  }
  return "(unit " + std::to_string(unit) + ")";
}

std::string
valueText(double v, const std::string& unit, int decimals)
{
  char buf[64];
  if (decimals >= 0) {
    std::snprintf(buf, sizeof(buf), "%.*f", std::min(decimals, 9), v);
  }
  else {
    std::snprintf(buf, sizeof(buf), "%.6g", v);
  }
  return unit.empty() ? std::string(buf) : std::string(buf) + " " + unit;
}

State::State(const DriverConfig& cfg)
  : m_cfg(cfg)
{
  // The named sources are there from the start, so the model knows of them
  // before their first event
  for (size_t i = 0; i < cfg.sources.size(); i++) {
    SourceState s;
    s.key         = lower(cfg.sources[i].name);
    s.name        = cfg.sources[i].name;
    s.description = cfg.sources[i].description;
    s.source      = static_cast<int>(i);
    s.unit        = cfg.sources[i].unit;
    s.decimals    = cfg.sources[i].decimals;
    m_sources[s.key] = s;
  }
}

SourceState&
State::entry(const std::string& key, bool& created)
{
  auto it = m_sources.find(key);
  created = (it == m_sources.end());
  if (created) {
    it = m_sources.emplace(key, SourceState{}).first;
    it->second.key = key;
  }
  return it->second;
}

std::vector<Change>
State::update(const EventInfo& e, time_t now)
{
  std::lock_guard<std::mutex> lk(m_mutex);
  std::vector<Change> out;

  auto apply = [&](SourceState& s, const Source* src) {
    Change c;
    c.key         = s.key;
    c.named       = (nullptr != src);
    c.hadValue    = (s.count > 0) && s.measurement;
    c.before      = s.value;
    c.stateBefore = s.state;
    s.guid        = e.guidText;
    const auto node = m_cfg.nodes.find(e.guidText);
    s.node        = (node != m_cfg.nodes.end()) ? node->second : "";
    s.vscpClass   = e.vscpClass;
    s.vscpType    = e.vscpType;
    if (e.measurement) {
      s.measurement = true;
      s.value       = e.value;
      s.sensorIndex = e.sensorIndex;
      if ((nullptr == src) || src->unit.empty()) {
        s.unit = unitText(e.vscpClass, e.vscpType, e.unit);
      }
      s.state.clear();
    }
    else {
      s.measurement = false;
      const auto st = (nullptr != src) ? src->states.find(e.vscpType) : std::map<int, std::string>::const_iterator();
      s.state       = ((nullptr != src) && (st != src->states.end())) ? st->second : typeWord(e.vscpClass, e.vscpType);
    }
    if (0 == s.count) {
      s.first = now;
    }
    s.last = now;
    s.count++;
    c.name        = s.name;
    c.measurement = s.measurement;
    c.value       = s.value;
    c.state       = s.state;
    out.push_back(c);
    remember(s, now);
  };

  for (size_t i = 0; i < m_cfg.sources.size(); i++) {
    const Source& src = m_cfg.sources[i];
    if (!src.events.empty() &&
        std::none_of(src.events.begin(), src.events.end(), [&](const ClassType& ct) { return ct.matches(e.vscpClass, e.vscpType); })) {
      continue;
    }
    if (!src.guid.matches(e.guid.data())) {
      continue;
    }
    if (src.sensorIndex && (!e.measurement || (*src.sensorIndex != e.sensorIndex))) {
      continue;
    }
    if (src.zone && (*src.zone != e.zone)) {
      continue;
    }
    if (src.subzone && (*src.subzone != e.subzone)) {
      continue;
    }
    bool created = false;
    apply(entry(lower(src.name), created), &src);
  }

  if (out.empty() && m_cfg.unnamedSources) {
    // Unnamed: a measurement per node, type and sensor; other events per
    // node and class
    std::string key = e.guidText + "/" + std::to_string(e.vscpClass);
    if (e.measurement) {
      key += "/" + std::to_string(e.vscpType) + "/" + std::to_string(e.sensorIndex);
    }
    bool created   = false;
    SourceState& s = entry(key, created);
    if (created) {
      const auto node = m_cfg.nodes.find(e.guidText);
      const std::string who = (node != m_cfg.nodes.end()) ? node->second : e.guidText;
      if (e.measurement) {
        s.name = typeWord(e.vscpClass, e.vscpType) + " (sensor " + std::to_string(e.sensorIndex) + ") of " + who;
      }
      else {
        std::string cls = lower(classToken(e.vscpClass));
        for (const char* head : { "vscp_class1_", "vscp_class2_" }) {
          if (0 == cls.rfind(head, 0)) {
            cls = cls.substr(std::strlen(head));
          }
        }
        std::replace(cls.begin(), cls.end(), '_', ' ');
        s.name = cls + " events of " + who;
      }
      m_unnamedOrder.push_back(key);
      while (m_unnamedOrder.size() > m_cfg.maxUnnamed) {
        m_sources.erase(m_unnamedOrder.front());
        m_unnamedOrder.erase(m_unnamedOrder.begin());
      }
    }
    if (m_sources.count(key)) {
      apply(s, nullptr);
    }
  }
  prune(now);
  return out;
}

void
State::remember(const SourceState& s, time_t now)
{
  m_history.push_back(Reading{ now, s.key, s.value, s.measurement ? std::string() : s.state });
}

void
State::prune(time_t now)
{
  while (!m_history.empty() &&
         ((m_history.size() > m_cfg.historySize) || (m_history.front().t + static_cast<time_t>(m_cfg.historyAge) < now))) {
    m_history.pop_front();
  }
}

std::string
State::table(time_t now) const
{
  std::lock_guard<std::mutex> lk(m_mutex);
  std::ostringstream os;
  // Named sources first, in the order of the configuration
  std::vector<const SourceState*> list;
  for (const auto& kv : m_sources) {
    list.push_back(&kv.second);
  }
  std::stable_sort(list.begin(), list.end(), [](const SourceState* a, const SourceState* b) {
    const int ia = (a->source < 0) ? 1 << 30 : a->source;
    const int ib = (b->source < 0) ? 1 << 30 : b->source;
    return (ia != ib) ? ia < ib : a->name < b->name;
  });
  for (const SourceState* s : list) {
    os << "- " << s->name << ": ";
    if (0 == s->count) {
      os << "no event yet";
    }
    else if (s->measurement) {
      os << valueText(s->value, s->unit, s->decimals) << " (" << ageText(now, s->last) << ")";
    }
    else {
      os << s->state << " (" << ageText(now, s->last) << ")";
    }
    if (!s->description.empty()) {
      os << " - " << s->description;
    }
    if (s->source >= 0) {
      const auto& states = m_cfg.sources[static_cast<size_t>(s->source)].states;
      if (!states.empty()) {
        os << " (its states:";
        for (const auto& kv : states) {
          os << " " << kv.second;
        }
        os << ")";
      }
    }
    os << "\n";
  }
  return os.str();
}

json
State::toJson(time_t now) const
{
  std::lock_guard<std::mutex> lk(m_mutex);
  json out = json::array();
  for (const auto& kv : m_sources) {
    const SourceState& s = kv.second;
    json j = { { "name", s.name }, { "named", s.source >= 0 }, { "count", s.count } };
    if (!s.description.empty()) {
      j["description"] = s.description;
    }
    if (s.count) {
      j["guid"]  = s.guid;
      j["class"] = s.vscpClass;
      j["type"]  = s.vscpType;
      j["last"]  = static_cast<int64_t>(s.last);
      j["age"]   = static_cast<int64_t>(now - s.last);
      if (s.measurement) {
        j["value"] = s.value;
        j["unit"]  = s.unit;
        j["text"]  = valueText(s.value, s.unit, s.decimals);
        if (s.sensorIndex >= 0) {
          j["sensor-index"] = s.sensorIndex;
        }
      }
      else {
        j["state"] = s.state;
        j["text"]  = s.state;
      }
      if (!s.node.empty()) {
        j["node"] = s.node;
      }
    }
    out.push_back(j);
  }
  return out;
}

std::vector<SourceStats>
State::stats(time_t now, uint32_t window) const
{
  std::lock_guard<std::mutex> lk(m_mutex);
  std::map<std::string, SourceStats> by;
  for (const auto& kv : m_sources) {
    SourceStats st;
    st.name        = kv.second.name;
    st.unit        = kv.second.unit;
    st.measurement = kv.second.measurement;
    st.lastSeen    = kv.second.count ? kv.second.last : 0;
    by[kv.first]   = st;
  }
  std::map<std::string, double> sums;
  const time_t from = now - static_cast<time_t>(window);
  for (const auto& r : m_history) {
    if (r.t < from) {
      continue;
    }
    auto it = by.find(r.key);
    if (it == by.end()) {
      continue;
    }
    SourceStats& st = it->second;
    if (r.state.empty()) {
      if (0 == st.readings) {
        st.min = st.max = st.first = r.value;
      }
      st.min  = std::min(st.min, r.value);
      st.max  = std::max(st.max, r.value);
      st.last = r.value;
      sums[r.key] += r.value;
      st.readings++;
    }
    else {
      st.states[r.state]++;
    }
  }
  std::vector<SourceStats> out;
  for (auto& kv : by) {
    if (kv.second.readings) {
      kv.second.mean = sums[kv.first] / static_cast<double>(kv.second.readings);
    }
    out.push_back(kv.second);
  }
  return out;
}

std::optional<SourceState>
State::find(const std::string& name) const
{
  std::lock_guard<std::mutex> lk(m_mutex);
  const std::string want = lower(name);
  for (const auto& kv : m_sources) {
    if (lower(kv.second.name) == want) {
      return kv.second;
    }
  }
  return std::nullopt;
}

std::optional<SourceState>
State::resolve(const std::string& name) const
{
  if (auto exact = find(name)) {
    return exact;
  }
  auto words = [](const std::string& s) {
    std::vector<std::string> out;
    std::string w;
    for (const char c : s + " ") {
      if (std::isalnum(static_cast<unsigned char>(c))) {
        w += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      }
      else if (!w.empty()) {
        out.push_back(w);
        w.clear();
      }
    }
    return out;
  };
  const auto want = words(name);
  if (want.empty()) {
    return std::nullopt;
  }
  std::lock_guard<std::mutex> lk(m_mutex);
  const SourceState* hit = nullptr;
  for (const auto& kv : m_sources) {
    if (kv.second.source < 0) {
      continue;
    }
    const auto have = words(kv.second.name);
    if (std::all_of(want.begin(), want.end(), [&](const std::string& w) { return std::find(have.begin(), have.end(), w) != have.end(); })) {
      if (hit) {
        return std::nullopt; // More than one
      }
      hit = &kv.second;
    }
  }
  return hit ? std::optional<SourceState>(*hit) : std::nullopt;
}

std::vector<std::string>
State::names(void) const
{
  std::lock_guard<std::mutex> lk(m_mutex);
  std::vector<std::string> out;
  for (const auto& kv : m_sources) {
    out.push_back(kv.second.name);
  }
  return out;
}

size_t
State::size(void) const
{
  std::lock_guard<std::mutex> lk(m_mutex);
  return m_sources.size();
}

} // namespace vscpllm
