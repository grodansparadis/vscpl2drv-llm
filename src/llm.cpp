// llm.cpp
//
// This file is part of the VSCP (https://www.vscp.org)
// The MIT License (MIT)
// Copyright © 2000-2027 Ake Hedman, the VSCP Project <info@vscp.org>
//

#include "llm.h"
#include "http.h"

#include <chrono>

using json = nlohmann::json;

namespace vscpllm {

namespace {

/// Models that think aloud (<think>...</think>) before the answer
std::string
withoutThinking(std::string s)
{
  for (;;) {
    const auto a = s.find("<think>");
    if (std::string::npos == a) {
      break;
    }
    const auto b = s.find("</think>", a);
    s.erase(a, (std::string::npos == b) ? std::string::npos : b + 8 - a);
  }
  return s;
}

/// The /v1 base of an OpenAI-style server: url, or url + "/v1"
std::string
openAiBase(const std::string& url)
{
  if ((url.size() >= 3) && (0 == url.compare(url.size() - 3, 3, "/v1"))) {
    return url;
  }
  return url + "/v1";
}

} // namespace

json
extractJson(const std::string& text)
{
  const std::string s = withoutThinking(text);
  // The whole text first, then the first {...} that parses
  try {
    json j = json::parse(s);
    if (j.is_object()) {
      return j;
    }
  }
  catch (const json::exception&) {
  }
  for (size_t start = s.find('{'); std::string::npos != start; start = s.find('{', start + 1)) {
    int depth   = 0;
    bool inStr  = false;
    bool escape = false;
    for (size_t i = start; i < s.size(); i++) {
      const char c = s[i];
      if (inStr) {
        if (escape) {
          escape = false;
        }
        else if ('\\' == c) {
          escape = true;
        }
        else if ('"' == c) {
          inStr = false;
        }
        continue;
      }
      if ('"' == c) {
        inStr = true;
      }
      else if ('{' == c) {
        depth++;
      }
      else if ('}' == c) {
        if (0 == --depth) {
          try {
            json j = json::parse(s.substr(start, i - start + 1));
            if (j.is_object()) {
              return j;
            }
          }
          catch (const json::exception&) {
          }
          break;
        }
      }
    }
  }
  std::string head = s.substr(0, 200);
  for (auto& c : head) {
    if (('\n' == c) || ('\r' == c)) {
      c = ' ';
    }
  }
  throw LlmError("The model did not answer with JSON: " + head);
}

LlmClient::LlmClient(const LlmSettings& s)
  : m_s(s)
{
}

std::string
LlmClient::chat(const std::vector<ChatMessage>& messages, const nlohmann::ordered_json* schema)
{
  using ojson = nlohmann::ordered_json;
  ojson msgs = ojson::array();
  for (const auto& m : messages) {
    msgs.push_back({ { "role", m.role }, { "content", m.content } });
  }
  HttpRequest req;
  req.timeout   = m_s.timeout;
  req.tlsVerify = m_s.tlsVerify;
  req.headers.push_back("Content-Type: application/json");
  if (!m_s.apiKey.empty()) {
    req.headers.push_back("Authorization: Bearer " + m_s.apiKey);
  }
  ojson body;
  if ("ollama" == m_s.api) {
    req.url = m_s.url + "/api/chat";
    body    = { { "model", m_s.model }, { "messages", msgs }, { "stream", false } };
    ojson options = { { "temperature", m_s.temperature }, { "num_predict", m_s.maxTokens } };
    if (m_s.contextSize > 0) {
      options["num_ctx"] = m_s.contextSize;
    }
    body["options"] = options;
    if (nullptr != schema) {
      if ("schema" == m_s.jsonMode) {
        body["format"] = *schema;
      }
      else if ("object" == m_s.jsonMode) {
        body["format"] = "json";
      }
    }
    if (!m_s.keepAlive.empty()) {
      body["keep_alive"] = m_s.keepAlive;
    }
  }
  else {
    req.url = openAiBase(m_s.url) + "/chat/completions";
    body    = { { "model", m_s.model },
                { "messages", msgs },
                { "stream", false },
                { "temperature", m_s.temperature },
                { "max_tokens", m_s.maxTokens } };
    if (nullptr != schema) {
      if ("schema" == m_s.jsonMode) {
        body["response_format"] = { { "type", "json_schema" },
                                    { "json_schema", { { "name", "answer" }, { "schema", *schema } } } };
      }
      else if ("object" == m_s.jsonMode) {
        body["response_format"] = { { "type", "json_object" } };
      }
    }
  }
  req.body = body.dump();

  m_requests++;
  const auto t0 = std::chrono::steady_clock::now();
  HttpResponse resp;
  try {
    resp = httpSendOk(req, "The model at " + m_s.url);
  }
  catch (const HttpError& e) {
    m_failures++;
    throw LlmError(e.what());
  }
  m_lastSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

  json j;
  try {
    j = json::parse(resp.body);
  }
  catch (const json::exception&) {
    m_failures++;
    throw LlmError("The model server did not answer with JSON");
  }
  std::string content;
  try {
    if ("ollama" == m_s.api) {
      content = j.at("message").at("content").get<std::string>();
    }
    else {
      content = j.at("choices").at(0).at("message").at("content").get<std::string>();
    }
  }
  catch (const json::exception&) {
    m_failures++;
    std::string err = j.contains("error") ? j["error"].dump() : resp.body.substr(0, 200);
    throw LlmError("The model server gave no answer: " + err);
  }
  return withoutThinking(content);
}

json
LlmClient::chatJson(const std::vector<ChatMessage>& messages, const nlohmann::ordered_json& schema)
{
  const std::string text = chat(messages, &schema);
  try {
    return extractJson(text);
  }
  catch (const LlmError&) {
    m_failures++;
    throw;
  }
}

std::vector<std::string>
LlmClient::models(void)
{
  HttpRequest req;
  req.method    = "GET";
  req.timeout   = 10;
  req.tlsVerify = m_s.tlsVerify;
  if (!m_s.apiKey.empty()) {
    req.headers.push_back("Authorization: Bearer " + m_s.apiKey);
  }
  req.url = ("ollama" == m_s.api) ? m_s.url + "/api/tags" : openAiBase(m_s.url) + "/models";
  HttpResponse resp;
  try {
    resp = httpSendOk(req, "The model server at " + m_s.url);
  }
  catch (const HttpError& e) {
    throw LlmError(e.what());
  }
  std::vector<std::string> out;
  try {
    const json j = json::parse(resp.body);
    if (j.contains("models")) {
      for (const auto& m : j["models"]) {
        out.push_back(m.value("name", m.value("model", "")));
      }
    }
    if (j.contains("data")) {
      for (const auto& m : j["data"]) {
        out.push_back(m.value("id", ""));
      }
    }
  }
  catch (const json::exception&) {
    throw LlmError("The model server did not list its models");
  }
  return out;
}

} // namespace vscpllm
