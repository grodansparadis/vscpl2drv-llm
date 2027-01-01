// assistant.h
//
// A question or a command in plain text: the model gets what the system
// knows (the sources), what it may do (the actions) and the rule format, and
// answers with JSON: a reply, actions to send, and maybe a rule. The driver
// checks the actions and the rule before anything happens.
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//

#ifndef VSCPL2DRV_LLM_ASSISTANT_H
#define VSCPL2DRV_LLM_ASSISTANT_H

#include "actions.h"
#include "config.h"
#include "llm.h"
#include "rules.h"
#include "state.h"

#include <nlohmann/json.hpp>

#include <ctime>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace vscpllm {

/// A command that waits for a confirmation
struct Pending {
  std::string id;
  std::vector<ActionCall> calls;
  std::string text; ///< "living room light on (level 50)"
  time_t expires = 0;
};

struct AskResult {
  std::string reply;
  std::vector<std::string> done;    ///< Actions sent
  std::vector<std::string> errors;  ///< Actions or a rule that were not accepted
  std::vector<Pending> pending;     ///< Waiting for /api/confirm
  nlohmann::json rule;              ///< The rule made, or null
  double seconds = 0;
  nlohmann::json answers = nlohmann::json::array(); ///< The model's answers (shown with "debug")
  nlohmann::json toJson(bool withAnswers = false) const;
};

class Assistant {
public:
  /// send: puts an event on the way to the daemon
  Assistant(const DriverConfig& cfg, State& state, Rules& rules, LlmClient& llm, std::function<void(const OutEvent&)> send,
            const uint8_t* driverGuid);

  /// A question or command. session: keeps the last turns of a conversation
  /// (empty: none). ruleOnly: the text describes a rule, nothing is done now.
  /// Throws LlmError when the model can not be reached.
  AskResult ask(const std::string& text, const std::string& session, bool ruleOnly = false);

  /// Send a waiting command; false when there is no such id (or it expired)
  bool confirm(const std::string& id, std::vector<std::string>& done, std::vector<std::string>& errors);
  bool cancel(const std::string& id);

  /// Run actions now (a rule, or the API); errors for the ones not sent
  void run(const std::vector<ActionCall>& calls, const std::string& why, std::vector<std::string>& done,
           std::vector<std::string>& errors);

  /// The system prompt (for the tests and /api/prompt)
  std::string systemPrompt(time_t now) const;

  nlohmann::ordered_json answerSchema(void) const;

private:
  void expire(time_t now);
  std::string examples(void) const;

  const DriverConfig& m_cfg;
  State& m_state;
  Rules& m_rules;
  LlmClient& m_llm;
  std::function<void(const OutEvent&)> m_send;
  uint8_t m_guid[16] = { 0 };

  std::mutex m_mutex;
  std::map<std::string, Pending> m_pending;
  std::map<std::string, std::deque<ChatMessage>> m_sessions;
  std::map<std::string, time_t> m_sessionUsed;
  uint64_t m_nextPending = 1;
};

} // namespace vscpllm

#endif
