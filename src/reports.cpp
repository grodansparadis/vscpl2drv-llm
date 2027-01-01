// reports.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//

#include "reports.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <sstream>

using json = nlohmann::json;

namespace vscpllm {

namespace {

const Source*
sourceNamed(const DriverConfig& cfg, const std::string& name)
{
  for (const auto& s : cfg.sources) {
    if (s.name == name) {
      return &s;
    }
  }
  return nullptr;
}

std::string
duration(long long s)
{
  char buf[48];
  if (s < 5400) {
    std::snprintf(buf, sizeof(buf), "%lld min", (s + 30) / 60);
  }
  else if (s < 2 * 86400) {
    std::snprintf(buf, sizeof(buf), "%.1f h", static_cast<double>(s) / 3600.0);
  }
  else {
    std::snprintf(buf, sizeof(buf), "%.1f days", static_cast<double>(s) / 86400.0);
  }
  return buf;
}

} // namespace

json
Report::toJson(void) const
{
  return { { "time", static_cast<int64_t>(time) },
           { "window", window },
           { "summary", summary },
           { "notes", notes },
           { "findings", findings },
           { "statistics", statistics },
           { "unusual", unusual },
           { "error", error },
           { "seconds", seconds } };
}

std::string
Report::toText(void) const
{
  std::string s = summary;
  for (const auto& n : notes) {
    s += "\n- " + n;
  }
  if (!findings.empty()) {
    s += "\n\nFound:";
    for (const auto& f : findings) {
      s += "\n- " + f;
    }
  }
  return s;
}

std::string
statisticsText(const std::vector<SourceStats>& stats, const DriverConfig& cfg, time_t now)
{
  std::ostringstream os;
  for (const auto& st : stats) {
    const Source* src = sourceNamed(cfg, st.name);
    const int dec     = src ? src->decimals : -1;
    os << "- " << st.name << ": ";
    if (st.readings) {
      os << st.readings << " readings, min " << valueText(st.min, st.unit, dec) << ", max "
         << valueText(st.max, st.unit, dec) << ", mean " << valueText(st.mean, st.unit, std::max(dec, 1))
         << ", first " << valueText(st.first, st.unit, dec) << ", last " << valueText(st.last, st.unit, dec);
    }
    else if (!st.states.empty()) {
      bool first = true;
      for (const auto& kv : st.states) {
        os << (first ? "" : ", ") << kv.first << " " << kv.second << " time" << ((1 == kv.second) ? "" : "s");
        first = false;
      }
    }
    else if (st.lastSeen) {
      os << "no events in the period, last one " << duration(now - st.lastSeen) << " ago";
    }
    else {
      os << "no events at all";
    }
    os << "\n";
  }
  return os.str();
}

std::vector<std::string>
findings(const std::vector<SourceStats>& stats, const DriverConfig& cfg, time_t now)
{
  std::vector<std::string> out;
  for (const auto& st : stats) {
    const Source* src = sourceNamed(cfg, st.name);
    if (nullptr == src) {
      continue;
    }
    if (st.readings) {
      if (src->normalMax && (st.max > *src->normalMax)) {
        out.push_back(st.name + " was up to " + valueText(st.max, st.unit, src->decimals) + ", above its normal " +
                      valueText(*src->normalMax, st.unit, src->decimals));
      }
      if (src->normalMin && (st.min < *src->normalMin)) {
        out.push_back(st.name + " was down to " + valueText(st.min, st.unit, src->decimals) + ", below its normal " +
                      valueText(*src->normalMin, st.unit, src->decimals));
      }
    }
    if (src->expectEvery) {
      if (0 == st.lastSeen) {
        out.push_back("No event from " + st.name + " since the driver started");
      }
      else if (now - st.lastSeen > static_cast<time_t>(src->expectEvery)) {
        out.push_back("No event from " + st.name + " for " + duration(now - st.lastSeen) + " (expected every " +
                      duration(src->expectEvery) + ")");
      }
    }
  }
  return out;
}

Report
makeReport(const DriverConfig& cfg, const State& state, LlmClient* llm, time_t now)
{
  const auto t0 = std::chrono::steady_clock::now();
  Report r;
  r.time        = now;
  r.window      = cfg.reports.window;
  auto st = state.stats(now, cfg.reports.window);
  if (!cfg.sources.empty()) {
    // The named sources are what the report is about
    st.erase(std::remove_if(st.begin(), st.end(), [&](const SourceStats& s) { return nullptr == sourceNamed(cfg, s.name); }),
             st.end());
  }
  r.statistics  = statisticsText(st, cfg, now);
  r.findings    = findings(st, cfg, now);
  r.unusual     = !r.findings.empty();

  if (nullptr != llm) {
    std::ostringstream sys;
    sys << "You write short reports about a home and building automation system (VSCP), in " << cfg.language
        << ", for the people who live or work there. Plain words, no jargon. Mention what matters and what is "
           "unusual; do not list every number. Never make up values.\n";
    if (!cfg.site.empty()) {
      sys << "\nThe place:\n" << cfg.site << "\n";
    }
    if (!cfg.reports.instructions.empty()) {
      sys << "\n" << cfg.reports.instructions << "\n";
    }
    sys << "\nAnswer only with a JSON object: {\"summary\": two to five sentences, \"unusual\": true when something "
           "needs attention, \"notes\": [short points worth knowing]}.";
    std::ostringstream user;
    user << "The last " << duration(cfg.reports.window) << " up to now:\n" << r.statistics;
    if (!r.findings.empty()) {
      user << "\nFound by the system (outside the normal range, or silent):\n";
      for (const auto& f : r.findings) {
        user << "- " << f << "\n";
      }
    }
    using ojson         = nlohmann::ordered_json;
    const ojson schema = { { "type", "object" },
                          { "properties",
                            { { "summary", { { "type", "string" } } },
                              { "unusual", { { "type", "boolean" } } },
                              { "notes", { { "type", "array" }, { "items", { { "type", "string" } } } } } } },
                          { "required", ojson::array({ "summary", "unusual" }) } };
    try {
      const json j = llm->chatJson({ { "system", sys.str() }, { "user", user.str() } }, schema);
      r.summary    = j.value("summary", "");
      if (j.contains("notes") && j["notes"].is_array()) {
        for (const auto& n : j["notes"]) {
          if (n.is_string()) {
            r.notes.push_back(n.get<std::string>());
          }
        }
      }
      if (j.contains("unusual") && j["unusual"].is_boolean() && j["unusual"].get<bool>()) {
        r.unusual = true;
      }
    }
    catch (const LlmError& e) {
      r.error = e.what();
    }
  }
  if (r.summary.empty()) {
    // No model (or it failed): the findings say what matters
    r.summary = r.findings.empty() ? "Nothing unusual." : std::to_string(r.findings.size()) + " thing(s) to look at.";
    if (r.notes.empty()) {
      std::istringstream is(r.statistics);
      std::string line;
      while (std::getline(is, line)) {
        if (line.size() > 2) {
          r.notes.push_back(line.substr(2));
        }
      }
    }
  }
  r.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  return r;
}

time_t
nextReport(const ReportSettings& rs, time_t after, time_t last)
{
  time_t next = 0;
  if (rs.interval) {
    next = (last ? last : after) + static_cast<time_t>(rs.interval);
    if (next <= after) {
      next = after + static_cast<time_t>(rs.interval);
    }
  }
  if (!rs.at.empty()) {
    struct tm lt {};
#ifdef _WIN32
    localtime_s(&lt, &after);
#else
    localtime_r(&after, &lt);
#endif
    for (int day = 0; day < 2; day++) {
      for (const int m : rs.at) {
        struct tm t = lt;
        t.tm_mday += day;
        t.tm_hour  = m / 60;
        t.tm_min   = m % 60;
        t.tm_sec   = 0;
        t.tm_isdst = -1;
        const time_t cand = std::mktime(&t);
        if ((cand > after) && ((0 == next) || (cand < next))) {
          next = cand;
        }
      }
    }
  }
  return next;
}

} // namespace vscpllm
