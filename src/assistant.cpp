// assistant.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2026 Ake Hedman, the VSCP Project <info@vscp.org>
//

#include "assistant.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstring>
#include <sstream>

using json = nlohmann::json;

namespace vscpllm {

namespace {

const size_t kSessionTurns   = 8;    ///< Messages kept per conversation
const size_t kMaxSessions    = 50;
const time_t kSessionTimeout = 1800; ///< A conversation is forgotten after 30 min

std::string
lower(std::string s)
{
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

std::string
localTimeText(time_t now)
{
  struct tm lt {};
#ifdef _WIN32
  localtime_s(&lt, &now);
#else
  localtime_r(&now, &lt);
#endif
  char buf[64];
  std::strftime(buf, sizeof(buf), "%A %Y-%m-%d %H:%M", &lt);
  return buf;
}

bool
isEmptyRule(const json& r)
{
  if (!r.is_object() || r.empty()) {
    return true;
  }
  // Small models fill in an empty rule instead of null
  const bool noThen = !r.contains("then") || !r["then"].is_array() || r["then"].empty();
  const bool noWhen = !r.contains("when") || !r["when"].is_object() || !r["when"].contains("source") ||
                      !r["when"]["source"].is_string() || r["when"]["source"].get<std::string>().empty();
  const bool noAt   = !r.contains("at") || !r["at"].is_string() || r["at"].get<std::string>().empty();
  return noThen && noWhen && noAt;
}

} // namespace

json
AskResult::toJson(bool withAnswers) const
{
  json j = { { "reply", reply }, { "done", done }, { "errors", errors }, { "seconds", seconds } };
  json p = json::array();
  for (const auto& x : pending) {
    p.push_back({ { "id", x.id }, { "text", x.text }, { "expires", static_cast<int64_t>(x.expires) } });
  }
  j["pending"] = p;
  j["rule"]    = rule;
  if (withAnswers) {
    j["model-answers"] = answers;
  }
  return j;
}

Assistant::Assistant(const DriverConfig& cfg, State& state, Rules& rules, LlmClient& llm,
                     std::function<void(const OutEvent&)> send, const uint8_t* driverGuid)
  : m_cfg(cfg)
  , m_state(state)
  , m_rules(rules)
  , m_llm(llm)
  , m_send(std::move(send))
{
  if (nullptr != driverGuid) {
    std::memcpy(m_guid, driverGuid, 16);
  }
}

nlohmann::ordered_json
Assistant::answerSchema(void) const
{
  using ojson = nlohmann::ordered_json;
  return ojson{
    { "type", "object" },
    { "properties",
      { { "reply", { { "type", "string" } } },
        { "actions", { { "type", "array" }, { "items", actionCallSchema(m_cfg.actions) } } },
        { "rule", { { "anyOf", ojson::array({ ruleSchema(m_cfg), { { "type", "null" } } }) } } } } },
    { "required", ojson::array({ "reply", "actions" }) },
  };
}

std::string
Assistant::examples(void) const
{
  using ojson = nlohmann::ordered_json;
  // Example answers made from this configuration, so their names are real.
  // Small models learn the format from examples much better than from rules.
  std::ostringstream os;
  const Source* stateSrc = nullptr;
  const Source* valueSrc = nullptr;
  for (const auto& s : m_cfg.sources) {
    if (!stateSrc && !s.states.empty()) {
      stateSrc = &s;
    }
    if (!valueSrc && s.states.empty() && (s.normalMin || s.normalMax)) {
      valueSrc = &s;
    }
  }
  const Action* a1 = m_cfg.actions.empty() ? nullptr : &m_cfg.actions[0];
  const Action* a2 = (m_cfg.actions.size() > 1) ? &m_cfg.actions[1] : a1;
  if (!a1) {
    return "";
  }
  auto paramsOf = [](const Action* a) {
    ojson p = ojson::object();
    for (const auto& prm : a->params) {
      p[prm.name] = prm.defaultValue ? *prm.defaultValue : std::round((prm.min + prm.max) / 2);
    }
    return p;
  };
  auto call = [&](const Action* a) {
    ojson c = { { "name", a->name } };
    if (!a->params.empty()) {
      c["params"] = paramsOf(a);
    }
    return c;
  };
  os << "\nExamples (the user's words, then your answer):\n";
  if (m_cfg.commands.enable) {
    os << "User: " << a1->name << (a1->params.empty() ? "" : " to " + paramsOf(a1).begin().value().dump()) << "\n"
       << ojson({ { "reply", "Done: " + a1->name + "." }, { "actions", ojson::array({ call(a1) }) }, { "rule", nullptr } }).dump()
       << "\n";
  }
  if (m_cfg.rules.enable) {
    if (stateSrc) {
      const std::string word = stateSrc->states.begin()->second;
      ojson rule = { { "name", stateSrc->name + " " + word + " in the evening" },
                    { "when", { { "source", stateSrc->name }, { "state", word } } },
                    { "after", "21:00" },
                    { "then", ojson::array({ call(a1) }) } };
      os << "User: when the " << stateSrc->name << " is " << word << " after 21:00, " << a1->name << "\n"
         << ojson({ { "reply", "A rule: when the " + stateSrc->name + " is " + word + " after 21:00, " + a1->name + "." },
                   { "actions", ojson::array() },
                   { "rule", rule } })
              .dump()
         << "\n";
    }
    if (valueSrc) {
      const double limit = valueSrc->normalMin ? *valueSrc->normalMin : *valueSrc->normalMax;
      const char* how    = valueSrc->normalMin ? "below" : "above";
      ojson rule = { { "name", valueSrc->name + " " + how },
                    { "when", { { "source", valueSrc->name }, { how, limit } } },
                    { "then", ojson::array({ call(a2) }) } };
      os << "User: if the " << valueSrc->name << " goes " << how << " " << limit << ", " << a2->name << "\n"
         << ojson({ { "reply", "A rule: when the " + valueSrc->name + " goes " + how + " " + ojson(limit).dump() + ", " +
                                a2->name + "." },
                   { "actions", ojson::array() },
                   { "rule", rule } })
              .dump()
         << "\n";
    }
    ojson rule = { { "name", a2->name + " on weekday evenings" },
                   { "at", "23:00" },
                   { "days", ojson::array({ "weekdays" }) },
                   { "then", ojson::array({ call(a2) }) } };
    os << "User: every weekday at 23:00 " << a2->name << "\n"
       << ojson({ { "reply", "A rule: on weekdays at 23:00, " + a2->name + "." }, { "actions", ojson::array() }, { "rule", rule } })
            .dump()
       << "\n";
  }
  return os.str();
}

std::string
Assistant::systemPrompt(time_t now) const
{
  // What does not change comes first: the model server can then keep it
  // (llama.cpp and Ollama reuse the start of the last prompt), so only the
  // time and the values at the end are read again for each question
  std::ostringstream os;
  os << "You are the assistant of a home and building automation system (VSCP). Answer in " << m_cfg.language << ".\n";
  if (!m_cfg.site.empty()) {
    os << "\nThe place:\n" << m_cfg.site << "\n";
  }
  if (m_cfg.commands.enable && !m_cfg.actions.empty()) {
    os << "\nActions the system can do (only these, with these exact names):\n" << actionsText(m_cfg.actions, m_cfg.commands.confirm);
  }
  else {
    os << "\nThe system can not do anything for you here: there are no actions.\n";
  }
  os << "\nAnswer only with a JSON object: {\"reply\": text for the user, \"actions\": [{\"name\": action name, "
        "\"params\": {...}}], \"rule\": a rule or null}.\n"
        "- A question: answer it in \"reply\" from the values at the end, short. Say so when a value is old or missing. "
        "Never make up a value.\n"
        "- A command to do something now: put the actions in \"actions\", and say in \"reply\" what is done. An action "
        "that waits for a person to confirm it is not done yet: say that it waits. When no action fits, say so and "
        "leave \"actions\" empty.\n";
  if (m_cfg.rules.enable) {
    os << "- A wish for something to happen by itself later or every time something happens (\"when ...\", "
          "\"every night at ...\", \"if ... then ...\"): put a rule in \"rule\" and say in \"reply\" what the rule "
          "does. Do not put the rule's actions in \"actions\". Sources are things the system measures or watches; "
          "actions are what it can do: \"when\" names a source, \"then\" names actions.\n"
          "- Otherwise \"actions\" is [] and \"rule\" is null.\n\n"
       << ruleFormatText();
  }
  else {
    os << "- Otherwise \"actions\" is []. Rules can not be made here; \"rule\" is null.\n";
  }
  os << examples();
  if (!m_cfg.instructions.empty()) {
    os << "\n" << m_cfg.instructions << "\n";
  }
  os << "\nNow it is " << localTimeText(now) << ".\n"
     << "The sources, with their last value or state and when it came:\n"
     << m_state.table(now);
  return os.str();
}

void
Assistant::expire(time_t now)
{
  for (auto it = m_pending.begin(); it != m_pending.end();) {
    it = (it->second.expires < now) ? m_pending.erase(it) : std::next(it);
  }
  for (auto it = m_sessionUsed.begin(); it != m_sessionUsed.end();) {
    if (it->second + kSessionTimeout < now) {
      m_sessions.erase(it->first);
      it = m_sessionUsed.erase(it);
    }
    else {
      ++it;
    }
  }
}

void
Assistant::run(const std::vector<ActionCall>& calls, const std::string& why, std::vector<std::string>& done,
               std::vector<std::string>& errors)
{
  for (const auto& c : calls) {
    try {
      OutEvent ev = buildEvent(m_cfg.actions, c, m_guid);
      (void)why;
      m_send(ev);
      done.push_back(callText(ActionCall{ ev.action, c.params }));
    }
    catch (const ConfigError& e) {
      errors.push_back(e.what());
    }
  }
}

AskResult
Assistant::ask(const std::string& text, const std::string& session, bool ruleOnly)
{
  const auto t0  = std::chrono::steady_clock::now();
  const time_t now = std::time(nullptr);
  std::vector<ChatMessage> msgs;
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    expire(now);
    msgs.push_back({ "system", systemPrompt(now) });
    if (!session.empty()) {
      const auto it = m_sessions.find(session);
      if (it != m_sessions.end()) {
        msgs.insert(msgs.end(), it->second.begin(), it->second.end());
      }
    }
  }
  msgs.push_back({ "user", ruleOnly ? "Make this a rule (do nothing now): " + text : text });

  const nlohmann::ordered_json schema = answerSchema();
  AskResult res;
  json answer;
  std::vector<ActionCall> calls;
  json ruleJson;
  Rule rule;
  bool haveRule = false;

  // Two tries: the second one is told what was wrong with the first
  for (int attempt = 0; attempt < 2; attempt++) {
    std::vector<std::string> problems;
    calls.clear();
    haveRule = false;
    try {
      answer = m_llm.chatJson(msgs, schema);
      res.answers.push_back(answer);
    }
    catch (const LlmError& e) {
      if ((0 == attempt) && (std::string(e.what()).find("did not answer with JSON") != std::string::npos)) {
        msgs.push_back({ "user", "Answer only with the JSON object described, nothing else." });
        continue;
      }
      throw;
    }
    res.reply = answer.value("reply", "");
    if (answer.contains("actions") && answer["actions"].is_array()) {
      for (const auto& a : answer["actions"]) {
        try {
          ActionCall c = parseCall(a);
          static const uint8_t noGuid[16] = { 0 };
          buildEvent(m_cfg.actions, c, noGuid); // Checks name and parameters
          calls.push_back(c);
        }
        catch (const ConfigError& e) {
          problems.push_back(e.what());
        }
      }
    }
    if (ruleOnly) {
      calls.clear();
    }
    if (!m_cfg.commands.enable && !calls.empty()) {
      problems.push_back("Commands are turned off here (commands.enable)");
      calls.clear();
    }
    if (calls.size() > m_cfg.commands.maxActions) {
      problems.push_back("At most " + std::to_string(m_cfg.commands.maxActions) + " actions at a time");
      calls.resize(m_cfg.commands.maxActions);
    }
    ruleJson = answer.contains("rule") ? answer["rule"] : json();
    if (!isEmptyRule(ruleJson) && ruleJson.contains("then") && ruleJson["then"].is_array()) {
      // The rule's actions are for later: models sometimes also put them in
      // "actions", which would run them now
      std::vector<std::string> later;
      for (const auto& t : ruleJson["then"]) {
        try {
          later.push_back(parseCall(t).name);
        }
        catch (const ConfigError&) {
        }
      }
      calls.erase(std::remove_if(calls.begin(), calls.end(),
                                 [&](const ActionCall& c) {
                                   return std::any_of(later.begin(), later.end(), [&](const std::string& n) {
                                     const Action* a = findAction(m_cfg.actions, n);
                                     return a && (a == findAction(m_cfg.actions, c.name));
                                   });
                                 }),
                  calls.end());
    }
    if (!isEmptyRule(ruleJson)) {
      if (!m_cfg.rules.enable) {
        problems.push_back("Rules are turned off here (rules.enable)");
      }
      else {
        try {
          rule     = m_rules.parse(ruleJson, m_state);
          haveRule = true;
        }
        catch (const ConfigError& e) {
          problems.push_back(std::string("The rule: ") + e.what());
        }
      }
    }
    if (ruleOnly && !haveRule && problems.empty()) {
      problems.push_back("There is no rule in \"rule\"");
    }
    if (problems.empty() || (1 == attempt)) {
      res.errors = problems;
      break;
    }
    // Tell the model what was wrong and let it try again
    std::string fix = "That answer can not be used:\n";
    for (const auto& p : problems) {
      fix += "- " + p + "\n";
    }
    fix += "Answer again with the whole JSON object: keep what was right, change only what is wrong, and use only "
           "the source and action names given.";
    msgs.push_back({ "assistant", answer.dump() });
    msgs.push_back({ "user", fix });
  }

  // Commands: sent now, or kept for a confirmation
  std::vector<ActionCall> now_, wait;
  for (const auto& c : calls) {
    const Action* a = findAction(m_cfg.actions, c.name);
    ((m_cfg.commands.confirm || (a && a->confirm)) ? wait : now_).push_back(c);
  }
  run(now_, "asked: " + text, res.done, res.errors);
  if (!wait.empty()) {
    std::lock_guard<std::mutex> lk(m_mutex);
    Pending p;
    p.id      = "c" + std::to_string(m_nextPending++);
    p.calls   = wait;
    p.expires = now + m_cfg.commands.confirmTime;
    for (size_t i = 0; i < wait.size(); i++) {
      p.text += (i ? ", " : "") + callText(wait[i]);
    }
    m_pending[p.id] = p;
    res.pending.push_back(p);
    // The model may say it is done: it is not, yet. Said in English when the
    // reply does not say it (in any language the line is added)
    if (lower(res.reply).find("confirm") == std::string::npos) {
      res.reply += (res.reply.empty() ? "" : "\n") + std::string("This waits for your confirmation: ") + p.text + ".";
    }
  }

  // A rule: kept, and run when rules.auto-enable is set
  if (haveRule) {
    rule.text    = text;
    rule.enabled = m_cfg.rules.autoEnable;
    try {
      const std::string id = m_rules.add(rule);
      res.rule             = Rules::toJson(*m_rules.get(id));
      res.rule["description"] = Rules::describe(*m_rules.get(id));
    }
    catch (const ConfigError& e) {
      res.errors.push_back(e.what());
    }
  }

  if (!session.empty()) {
    std::lock_guard<std::mutex> lk(m_mutex);
    if ((m_sessions.size() >= kMaxSessions) && !m_sessions.count(session) && !m_sessionUsed.empty()) {
      // Forget the conversation used longest ago
      auto oldest = m_sessionUsed.begin();
      for (auto it = m_sessionUsed.begin(); it != m_sessionUsed.end(); ++it) {
        if (it->second < oldest->second) {
          oldest = it;
        }
      }
      m_sessions.erase(oldest->first);
      m_sessionUsed.erase(oldest);
    }
    auto& turns = m_sessions[session];
    turns.push_back({ "user", text });
    turns.push_back({ "assistant", answer.dump() });
    while (turns.size() > kSessionTurns) {
      turns.pop_front();
    }
    m_sessionUsed[session] = now;
  }
  res.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  return res;
}

bool
Assistant::confirm(const std::string& id, std::vector<std::string>& done, std::vector<std::string>& errors)
{
  Pending p;
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    expire(std::time(nullptr));
    const auto it = m_pending.find(id);
    if (it == m_pending.end()) {
      return false;
    }
    p = it->second;
    m_pending.erase(it);
  }
  run(p.calls, "confirmed " + id, done, errors);
  return true;
}

bool
Assistant::cancel(const std::string& id)
{
  std::lock_guard<std::mutex> lk(m_mutex);
  return m_pending.erase(id) > 0;
}

} // namespace vscpllm
