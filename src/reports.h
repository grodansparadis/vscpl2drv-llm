// reports.h
//
// Watch and report: now and then (reports.interval, reports.at) the driver
// looks at the history of the sources. It finds the unusual readings itself
// (outside sources[].normal, no event within sources[].expect-every), and
// the model writes a short report from the statistics and the findings. The
// report goes to the log, to /api/reports, to a webhook and, when something
// is unusual, as a CLASS1.ALARM event.
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_REPORTS_H
#define VSCPL2DRV_LLM_REPORTS_H

#include "config.h"
#include "llm.h"
#include "state.h"

#include <nlohmann/json.hpp>

#include <ctime>
#include <string>
#include <vector>

namespace vscpllm {

struct Report {
  time_t time = 0;
  uint32_t window = 0;
  std::string summary;               ///< Written by the model (or from the findings)
  std::vector<std::string> notes;
  std::vector<std::string> findings; ///< Found by the driver
  bool unusual = false;              ///< Findings, or the model says so
  std::string statistics;            ///< The text the model got
  std::string error;                 ///< The model could not be used
  double seconds = 0;
  nlohmann::json toJson(void) const;
  std::string toText(void) const;
};

/// The statistics as text
std::string
statisticsText(const std::vector<SourceStats>& stats, const DriverConfig& cfg, time_t now);

/// Unusual readings and silent sources
std::vector<std::string>
findings(const std::vector<SourceStats>& stats, const DriverConfig& cfg, time_t now);

/// A report now. llm may be nullptr (reports.use-llm off)
Report
makeReport(const DriverConfig& cfg, const State& state, LlmClient* llm, time_t now);

/// When the next report is due after 'after'
time_t
nextReport(const ReportSettings& rs, time_t after, time_t last);

} // namespace vscpllm

#endif
