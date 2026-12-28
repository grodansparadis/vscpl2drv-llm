// state.h
//
// What the driver knows about the place: the last value or state of every
// source (named in the configuration, or seen in the events), and a history
// of readings for the reports.
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_STATE_H
#define VSCPL2DRV_LLM_STATE_H

#include "config.h"
#include "event.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <ctime>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace vscpllm {

struct SourceState {
  std::string key;          ///< Unique: the name of a named source, else GUID/class/type/sensor
  std::string name;
  std::string description;
  int source = -1;          ///< Index in DriverConfig::sources, -1: unnamed
  bool measurement = false; ///< value/unit are set
  double value     = 0;
  std::string unit;
  int decimals     = -1;
  std::string state;        ///< Non-measurement: "open", "turn on" ...
  std::string guid;
  std::string node;         ///< Name of the node (DriverConfig::nodes)
  uint16_t vscpClass = 0;
  uint16_t vscpType  = 0;
  int sensorIndex    = -1;
  time_t first       = 0;
  time_t last        = 0;
  uint64_t count     = 0;
};

/// What an event changed, for the rules
struct Change {
  std::string key;
  std::string name;
  bool named          = false;
  bool measurement    = false;
  double value        = 0;
  bool hadValue       = false; ///< There was a reading before
  double before       = 0;
  std::string state;
  std::string stateBefore;
};

struct SourceStats {
  std::string name;
  std::string unit;
  bool measurement = false;
  size_t readings  = 0;
  double min = 0, max = 0, mean = 0, first = 0, last = 0;
  std::map<std::string, size_t> states; ///< State -> times it came
  time_t lastSeen = 0;
};

/// "21.5 °C" with the source's decimals
std::string
valueText(double v, const std::string& unit, int decimals);

/// Unit text of a measurement type and unit code ("°C")
std::string
unitText(uint16_t vscpClass, uint16_t vscpType, int unit);

class State {
public:
  explicit State(const DriverConfig& cfg);

  /// An event: the sources it belongs to (one per named source that matches,
  /// else an unnamed one)
  std::vector<Change> update(const EventInfo& e, time_t now);

  /// The sources as a text table for the model
  std::string table(time_t now) const;

  /// The sources as JSON (/api/state)
  nlohmann::json toJson(time_t now) const;

  /// Statistics of each source over the last 'window' seconds
  std::vector<SourceStats> stats(time_t now, uint32_t window) const;

  /// A source by name (case is ignored), nullopt when there is none
  std::optional<SourceState> find(const std::string& name) const;

  /// A named source by a name that may be short ("garage" for "garage
  /// temperature"): the exact name, else the one named source whose name has
  /// all the words given. nullopt when there is none or more than one.
  std::optional<SourceState> resolve(const std::string& name) const;

  /// Names of the named sources and the unnamed ones seen
  std::vector<std::string> names(void) const;

  size_t size(void) const;

private:
  struct Reading {
    time_t t;
    std::string key;
    double value;
    std::string state;
  };

  SourceState& entry(const std::string& key, bool& created);
  void remember(const SourceState& s, time_t now);
  void prune(time_t now);

  const DriverConfig& m_cfg;
  mutable std::mutex m_mutex;
  std::map<std::string, SourceState> m_sources; ///< key -> state
  std::deque<Reading> m_history;
  std::vector<std::string> m_unnamedOrder;       ///< Oldest first, to drop when there are too many
};

} // namespace vscpllm

#endif
