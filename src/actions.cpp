// actions.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//

#include "actions.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <sstream>

using json = nlohmann::json;

namespace vscpllm {

namespace {

std::string
norm(const std::string& s)
{
  std::string out;
  for (const char c : s) {
    if (std::isalnum(static_cast<unsigned char>(c))) {
      out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    else if (!out.empty() && (' ' != out.back())) {
      out += ' ';
    }
  }
  while (!out.empty() && (' ' == out.back())) {
    out.pop_back();
  }
  return out;
}

std::string
number(double v)
{
  std::ostringstream os;
  os << v;
  return os.str();
}

} // namespace

const Action*
findAction(const std::vector<Action>& actions, const std::string& name)
{
  const std::string want = norm(name);
  for (const auto& a : actions) {
    if (norm(a.name) == want) {
      return &a;
    }
  }
  return nullptr;
}

OutEvent
buildEvent(const std::vector<Action>& actions, const ActionCall& call, const uint8_t* driverGuid)
{
  const Action* a = findAction(actions, call.name);
  if (nullptr == a) {
    throw ConfigError("There is no action '" + call.name + "'");
  }
  OutEvent ev;
  ev.vscpClass = a->vscpClass;
  ev.vscpType  = a->vscpType;
  ev.priority  = a->priority;
  ev.action    = a->name;
  std::memcpy(ev.guid, a->hasGuid ? a->guid : driverGuid, 16);
  ev.data = a->data;
  for (const auto& kv : call.params) {
    if (std::none_of(a->params.begin(), a->params.end(), [&](const ActionParam& p) { return norm(p.name) == norm(kv.first); })) {
      throw ConfigError("The action '" + a->name + "' has no parameter '" + kv.first + "'");
    }
  }
  for (const auto& p : a->params) {
    std::optional<double> v;
    for (const auto& kv : call.params) {
      if (norm(kv.first) == norm(p.name)) {
        v = kv.second;
      }
    }
    if (!v) {
      v = p.defaultValue;
    }
    if (!v) {
      throw ConfigError("The action '" + a->name + "' needs the parameter '" + p.name + "' (" + number(p.min) + ".." +
                        number(p.max) + ")");
    }
    if (!std::isfinite(*v) || (*v < p.min) || (*v > p.max)) {
      throw ConfigError("'" + p.name + "' of '" + a->name + "' must be " + number(p.min) + ".." + number(p.max) +
                        ", not " + number(*v));
    }
    // The margin rounds 50 x 2.55 (127.4999... in binary) to 128, as on paper
    ev.data[p.byte] = static_cast<uint8_t>(std::clamp<long>(std::lround(*v * p.scale * (1 + 1e-12)), 0, 255));
  }
  return ev;
}

ActionCall
parseCall(const json& j)
{
  ActionCall c;
  if (j.is_string()) {
    c.name = j.get<std::string>();
    return c;
  }
  if (!j.is_object()) {
    throw ConfigError("An action must be {\"name\": ..., \"params\": {...}}");
  }
  for (const char* key : { "name", "action" }) {
    if (j.contains(key) && j[key].is_string()) {
      c.name = j[key].get<std::string>();
    }
  }
  if (c.name.empty()) {
    throw ConfigError("An action has no name");
  }
  if (j.contains("params") && j["params"].is_object()) {
    for (auto it = j["params"].begin(); it != j["params"].end(); ++it) {
      if (it.value().is_number()) {
        c.params[it.key()] = it.value().get<double>();
      }
      else if (it.value().is_string()) {
        try {
          size_t used    = 0;
          const double v = std::stod(it.value().get<std::string>(), &used);
          if (used) {
            c.params[it.key()] = v;
            continue;
          }
        }
        catch (...) {
        }
        throw ConfigError("The parameter '" + it.key() + "' of '" + c.name + "' must be a number");
      }
      else if (it.value().is_boolean()) {
        c.params[it.key()] = it.value().get<bool>() ? 1 : 0;
      }
      else if (!it.value().is_null()) {
        throw ConfigError("The parameter '" + it.key() + "' of '" + c.name + "' must be a number");
      }
    }
  }
  return c;
}

json
callToJson(const ActionCall& c)
{
  json j = { { "name", c.name } };
  if (!c.params.empty()) {
    j["params"] = c.params;
  }
  return j;
}

nlohmann::ordered_json
actionCallSchema(const std::vector<Action>& actions)
{
  using ojson = nlohmann::ordered_json;
  if (actions.empty()) {
    return { { "type", "object" },
             { "properties", { { "name", { { "type", "string" } } } } },
             { "required", ojson::array({ "name" }) } };
  }
  ojson plain = ojson::array(); // The actions without parameters, in one choice
  ojson choices = ojson::array();
  for (const auto& a : actions) {
    if (a.params.empty()) {
      plain.push_back(a.name);
      continue;
    }
    ojson props    = ojson::object();
    ojson required = ojson::array();
    for (const auto& p : a.params) {
      props[p.name] = { { "type", "number" }, { "minimum", p.min }, { "maximum", p.max } };
      if (!p.defaultValue) {
        required.push_back(p.name);
      }
    }
    choices.push_back({ { "type", "object" },
                        { "properties",
                          { { "name", { { "type", "string" }, { "enum", ojson::array({ a.name }) } } },
                            { "params",
                              { { "type", "object" },
                                { "properties", props },
                                { "required", required },
                                { "additionalProperties", false } } } } },
                        { "required", ojson::array({ "name", "params" }) },
                        { "additionalProperties", false } });
  }
  if (!plain.empty()) {
    choices.insert(choices.begin(),
                   ojson{ { "type", "object" },
                          { "properties", { { "name", { { "type", "string" }, { "enum", plain } } } } },
                          { "required", ojson::array({ "name" }) },
                          { "additionalProperties", false } });
  }
  return (1 == choices.size()) ? choices[0] : ojson{ { "anyOf", choices } };
}

std::string
actionsText(const std::vector<Action>& actions, bool allConfirm)
{
  std::ostringstream os;
  for (const auto& a : actions) {
    os << "- \"" << a.name << "\"";
    if (!a.description.empty()) {
      os << ": " << a.description;
    }
    if (!a.params.empty()) {
      os << ". Parameters:";
      for (const auto& p : a.params) {
        os << " " << p.name << " (" << number(p.min) << ".." << number(p.max);
        if (p.defaultValue) {
          os << ", default " << number(*p.defaultValue);
        }
        os << ")";
        if (!p.description.empty()) {
          os << " " << p.description;
        }
      }
    }
    if (allConfirm || a.confirm) {
      os << " (waits for a person to confirm it)";
    }
    os << "\n";
  }
  return os.str();
}

json
actionsJson(const std::vector<Action>& actions)
{
  json out = json::array();
  for (const auto& a : actions) {
    json j = { { "name", a.name }, { "description", a.description }, { "class", a.vscpClass }, { "type", a.vscpType },
               { "confirm", a.confirm } };
    json ps = json::array();
    for (const auto& p : a.params) {
      json pj = { { "name", p.name }, { "min", p.min }, { "max", p.max }, { "description", p.description } };
      if (p.defaultValue) {
        pj["default"] = *p.defaultValue;
      }
      ps.push_back(pj);
    }
    j["params"] = ps;
    out.push_back(j);
  }
  return out;
}

std::string
callText(const ActionCall& c)
{
  std::string s = c.name;
  if (!c.params.empty()) {
    s += " (";
    bool first = true;
    for (const auto& kv : c.params) {
      s += (first ? "" : ", ") + kv.first + " " + number(kv.second);
      first = false;
    }
    s += ")";
  }
  return s;
}

} // namespace vscpllm
