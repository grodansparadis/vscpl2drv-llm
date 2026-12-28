// rules.h
//
// Rules: "when the front door opens after 22:00, turn on the hall light".
// The model writes a rule as JSON from the text; the driver checks it and
// runs it on the events, without the model.
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_RULES_H
#define VSCPL2DRV_LLM_RULES_H

#include "actions.h"
#include "config.h"
#include "event.h"
#include "state.h"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <ctime>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace vscpllm {

/// A test of a source: its state is a word, or its value above or below a limit
struct Test {
  std::string source;
  std::optional<std::string> state;
  std::optional<double> above;
  std::optional<double> below;
};

struct Rule {
  std::string id;
  std::string name;
  std::string text;          ///< What it was made from
  bool enabled = false;
  Test when;                 ///< No state/above/below: any event of the source
  int at = -1;               ///< Instead of "when": every day at this minute (after midnight)
  std::vector<Test> onlyIf;  ///< Tests of the current values of other sources
  int after  = -1;           ///< Minutes after midnight, -1: none
  int before = -1;
  uint8_t days = 0x7f;       ///< Bit 0 Sunday .. bit 6 Saturday
  uint32_t cooldown = 60;    ///< Least seconds between two firings
  std::vector<ActionCall> then;
  time_t created  = 0;
  time_t lastFired = 0;
  uint64_t fired   = 0;
};

/// The rule format for the model, as a JSON schema
nlohmann::ordered_json
ruleSchema(const DriverConfig& cfg);

/// The rule format as text for the model
std::string
ruleFormatText(void);

class Rules {
public:
  /// sources/actions: to check the rules against
  Rules(const DriverConfig& cfg);

  /// A rule from JSON (from the model or the API), checked against the
  /// sources and actions; throws ConfigError. The id is set when it has none.
  Rule parse(const nlohmann::json& j, const State& state) const;

  /// Adds a checked rule; returns its id. Throws ConfigError when there are
  /// too many.
  std::string add(Rule r);

  bool remove(const std::string& id);
  bool enable(const std::string& id, bool on);
  std::optional<Rule> get(const std::string& id) const;
  std::vector<Rule> list(void) const;

  /// The rules that fire on these changes, with the actions to run
  struct Firing {
    std::string rule;
    std::string id;
    std::vector<ActionCall> then;
  };
  std::vector<Firing> onChanges(const std::vector<Change>& changes, const State& state, time_t now);

  /// The rules with "at" that are due (called about once a second)
  std::vector<Firing> onTick(const State& state, time_t now);

  /// Load and save the rules file (rules.file); load is quiet when there is none
  void load(void);
  void save(void) const;

  static nlohmann::json toJson(const Rule& r);
  static std::string describe(const Rule& r);

private:
  bool timeOk(const Rule& r, time_t now) const;
  int m_lastTickMinute = -1;
  bool testOk(const Test& t, const State& state) const;
  void saveLocked(void) const;

  const DriverConfig& m_cfg;
  mutable std::mutex m_mutex;
  std::vector<Rule> m_rules;
  uint64_t m_nextId = 1;
};

} // namespace vscpllm

#endif
