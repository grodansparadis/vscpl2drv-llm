// test_driver.cpp
//
// The driver end to end through its HTTP API, with a mock model server that
// answers like Ollama or an OpenAI-style server: questions, commands, a
// command that waits for a confirmation, a wrong action the model corrects,
// rules made from text, reports to a webhook with an alarm event, the API
// token, and a model that is down or does not answer with JSON.
//
//   test_driver <path to examples/home/vscpl2drv-llm.json>
//

#include "driver.h"
#include "http.h"
#include "mockservers.h"
#include "testutil.h"

#include <vscp-class.h>
#include <vscp-type.h>

#include <csignal>
#include <cstring>

using namespace vscpllm;
using testutil::check;
using json = nlohmann::json;

namespace {

const char* kGuid = "FF:FF:FF:FF:FF:FF:FF:F5:0A:00:00:00:00:00:00:00";

/// The model: answers from the last user message
std::pair<int, std::string>
model(const mock::HttpServer::Request& req, bool ollama)
{
  if ((req.path == "/v1/models") || (req.path == "/api/tags")) {
    return { 200, ollama ? R"({"models": [{"name": "test-model:latest"}]})" : R"({"data": [{"id": "test-model"}]})" };
  }
  const json body = json::parse(req.body);
  const auto& msgs = body["messages"];
  const std::string system = msgs[0]["content"];
  const std::string user   = msgs.back()["content"];
  std::string answer;
  if (system.find("You write short reports") != std::string::npos) {
    answer = R"({"summary": "The living room was warm in the afternoon.", "unusual": true, "notes": ["The door opened twice."]})";
  }
  else if (user == "How warm is it in the garage?") {
    // Answers from what the prompt says
    const bool known = system.find("garage temperature: 4.5 °C") != std::string::npos;
    answer = json({ { "reply", known ? "It is 4.5 °C in the garage." : "I do not know." }, { "actions", json::array() }, { "rule", nullptr } }).dump();
  }
  else if (user == "Turn on the hall light") {
    answer = R"({"reply": "Done.", "actions": [{"name": "hall light on"}], "rule": null})";
  }
  else if (user == "Living room to 40") {
    answer = R"({"reply": "Done.", "actions": [{"name": "living room lights", "params": {"level": 40}}], "rule": null})";
  }
  else if (user == "Heat the garage") {
    answer = R"({"reply": "The heater is on.", "actions": [{"name": "garage heater on"}], "rule": null})";
  }
  else if (user == "Turn on the attic light") {
    answer = R"({"reply": "Done.", "actions": [{"name": "attic light on"}], "rule": null})";
  }
  else if (user.find("That answer can not be used") == 0) {
    answer = (user.find("There is no action 'attic light on'") != std::string::npos)
               ? R"({"reply": "There is no light in the attic.", "actions": [], "rule": null})"
               : R"({"reply": "?", "actions": [], "rule": null})";
  }
  else if ((user == "When the front door opens, turn on the hall light") ||
           (user == "Make this a rule (do nothing now): door rule")) {
    // Also puts the rule's action in "actions": the driver must not run it now
    answer = R"({"reply": "A rule.", "actions": [{"name": "hall light on"}],
                 "rule": {"name": "door light", "when": {"source": "front door", "state": "open"}, "then": [{"name": "hall light on"}]}})";
  }
  else if (user == "Every evening at 22:00, porch light off") {
    answer = R"(Here you are: ```json
{"reply": "A rule.", "actions": [], "rule": {"at": "22:00", "then": ["porch light off"]}}
```)";
  }
  else if (user == "What do you think?") {
    answer = R"({"reply": "Nothing to do.", "actions": [], "rule": {"name": "", "when": {"source": ""}, "then": []}})";
  }
  else {
    answer = "I am not a JSON machine.";
  }
  if (ollama) {
    return { 200, json({ { "model", "test-model" }, { "message", { { "role", "assistant" }, { "content", answer } } }, { "done", true } }).dump() };
  }
  return { 200, json({ { "choices", json::array({ { { "message", { { "role", "assistant" }, { "content", answer } } } } }) } }).dump() };
}

HttpResponse
getPage(const std::string& url)
{
  HttpRequest req;
  req.method  = "GET";
  req.url     = url;
  req.timeout = 10;
  return httpSend(req);
}

struct Api {
  std::string base;
  std::string token;
  std::pair<long, json> call(const std::string& method, const std::string& path, const json& body = nullptr)
  {
    HttpRequest req;
    req.method = method;
    req.url    = base + path;
    req.timeout = 30;
    req.headers.push_back("Content-Type: application/json");
    if (!token.empty()) {
      req.headers.push_back("Authorization: Bearer " + token);
    }
    if (!body.is_null()) {
      req.body = body.dump();
    }
    const HttpResponse r = httpSend(req);
    json j = json::parse(r.body, nullptr, false);
    return { r.status, j };
  }
};

/// An event of the driver to the daemon, or one with class 0xffff after the timeout
vscpEvent
readEvent(LlmDriver& d, uint32_t ms = 2000)
{
  vscpEvent ev;
  std::memset(&ev, 0, sizeof(ev));
  if (!d.read(&ev, ms)) {
    ev.vscp_class = 0xffff;
  }
  return ev;
}

std::vector<uint8_t>
dataOf(vscpEvent& ev)
{
  std::vector<uint8_t> d(ev.pdata, ev.pdata + ev.sizeData);
  delete[] ev.pdata;
  ev.pdata = nullptr;
  return d;
}

testutil::TestEvent
garage(float v)
{
  testutil::TestEvent e(VSCP_CLASS1_MEASUREMENT, VSCP_TYPE_MEASUREMENT_TEMPERATURE, testutil::measurementFloat(v, 1, 0), 2);
  e.ev.GUID[7] = 0xfe;
  return e;
}

testutil::TestEvent
door(bool open)
{
  testutil::TestEvent e(VSCP_CLASS1_INFORMATION, open ? VSCP_TYPE_INFORMATION_OPENED : VSCP_TYPE_INFORMATION_CLOSED, { 0, 0, 0 },
                        0x10);
  e.ev.GUID[7] = 0xfe;
  return e;
}

DriverConfig
baseConfig(const char* path, const std::string& modelUrl, const std::string& folder)
{
  DriverConfig cfg     = loadConfig(path);
  cfg.llm.api          = "openai";
  cfg.llm.url          = modelUrl;
  cfg.llm.model        = "test-model";
  cfg.llm.timeout      = 10;
  cfg.http.listen      = "http://127.0.0.1:0";
  cfg.rules.file       = folder + "/rules.json";
  cfg.reports.enable   = false; // Made on request in the test
  cfg.logging.consoleLevel = "warning";
  return cfg;
}

void
testOpenAi(const char* path, const std::string& folder)
{
  mock::HttpServer llm, hook;
  llm.respond([](const mock::HttpServer::Request& r) { return model(r, false); });
  DriverConfig cfg           = baseConfig(path, llm.url(), folder);
  cfg.reports.webhookUrl     = hook.url() + "/report";
  cfg.reports.webhookHeaders = { "X-Test: 1" };
  LlmDriver d;
  d.open(cfg, kGuid);
  Api api{ "http://127.0.0.1:" + std::to_string(d.httpPort()), "" };

  auto [st, status] = api.call("GET", "/api/status");
  check((200 == st) && (status["model"] == "test-model") && (status["sources"] == 6), "status");
  const auto page = getPage(api.base + "/");
  check((200 == page.status) && (page.body.find("VSCP assistant") != std::string::npos), "the chat page");

  // A question, answered from what the driver knows
  d.write(garage(4.5f).get());
  check(d.waitIdle(5000), "idle");
  auto [s1, a1] = api.call("POST", "/api/ask", { { "text", "How warm is it in the garage?" } });
  check((200 == s1) && (a1["reply"] == "It is 4.5 °C in the garage."), "question: " + a1.dump());
  const auto sent = nlohmann::ordered_json::parse(llm.requests().back().body);
  check(sent["response_format"]["type"] == "json_schema", "the answer schema is sent");
  const std::string order = sent["response_format"]["json_schema"]["schema"]["properties"].dump();
  check(order.find("\"reply\"") < order.find("\"actions\""), "the schema keeps its order");
  check(readEvent(d, 200).vscp_class == 0xffff, "a question sends nothing");

  // A command
  auto [s2, a2] = api.call("POST", "/api/ask", { { "text", "Turn on the hall light" } });
  check((200 == s2) && (a2["done"] == json::array({ "hall light on" })), "command: " + a2.dump());
  vscpEvent ev = readEvent(d);
  check((ev.vscp_class == VSCP_CLASS1_CONTROL) && (ev.vscp_type == VSCP_TYPE_CONTROL_TURNON) && (0xF5 == ev.GUID[7]) &&
          (0x0A == ev.GUID[8]),
        "the action's event, with the driver's GUID");
  check(dataOf(ev) == std::vector<uint8_t>{ 0, 1, 1 }, "the action's data");
  auto [s2b, a2b] = api.call("POST", "/api/ask", { { "text", "Living room to 40" } });
  ev = readEvent(d);
  check((ev.vscp_type == VSCP_TYPE_CONTROL_CHANGE_LEVEL) && (dataOf(ev) == std::vector<uint8_t>{ 40, 1, 3 }), "a parameter");

  // A command that waits for a confirmation
  auto [s3, a3] = api.call("POST", "/api/ask", { { "text", "Heat the garage" } });
  check((200 == s3) && a3["done"].empty() && (1 == a3["pending"].size()), "waits: " + a3.dump());
  check(a3["reply"].get<std::string>().find("This waits for your confirmation: garage heater on.") != std::string::npos,
        "the reply says it waits");
  check(readEvent(d, 300).vscp_class == 0xffff, "nothing sent before the confirmation");
  const std::string pid = a3["pending"][0]["id"];
  auto [s4, a4] = api.call("POST", "/api/confirm/" + pid);
  check((200 == s4) && (a4["done"] == json::array({ "garage heater on" })), "confirmed");
  ev = readEvent(d);
  check((ev.vscp_type == VSCP_TYPE_CONTROL_TURNON) && (dataOf(ev) == std::vector<uint8_t>{ 0, 2, 1 }), "sent when confirmed");
  check(404 == api.call("POST", "/api/confirm/" + pid).first, "only once");

  // A wrong action: the model is told and answers again
  llm.clear();
  auto [s5, a5] = api.call("POST", "/api/ask", { { "text", "Turn on the attic light" } });
  check((200 == s5) && (a5["reply"] == "There is no light in the attic.") && a5["errors"].empty() && a5["done"].empty(),
        "corrected: " + a5.dump());
  check(2 == llm.requests().size(), "two requests to the model");
  check(readEvent(d, 200).vscp_class == 0xffff, "nothing sent for a wrong action");

  // A rule from text: kept, not enabled, its action not run now
  auto [s6, a6] = api.call("POST", "/api/ask", { { "text", "When the front door opens, turn on the hall light" } });
  check((200 == s6) && (a6["rule"]["id"] == "r1") && (a6["rule"]["enabled"] == false) && a6["done"].empty(), "rule: " + a6.dump());
  check(readEvent(d, 200).vscp_class == 0xffff, "the rule's action is not run now");
  d.write(door(true).get());
  check(readEvent(d, 500).vscp_class == 0xffff, "a disabled rule does nothing");
  auto [s7, a7] = api.call("POST", "/api/rules/r1/enable");
  check((200 == s7) && (a7["enabled"] == true), "enable");
  d.write(door(false).get());
  d.write(door(true).get());
  ev = readEvent(d);
  check((ev.vscp_type == VSCP_TYPE_CONTROL_TURNON) && (dataOf(ev) == std::vector<uint8_t>{ 0, 1, 1 }), "the rule fires");
  auto [s8, a8] = api.call("GET", "/api/rules");
  check((200 == s8) && (1 == a8.size()) && (a8[0]["fired"] == 1), "rules list");

  // A rule in JSON from fenced text, one as JSON through the API, one from /api/rules text
  auto [s9, a9] = api.call("POST", "/api/ask", { { "text", "Every evening at 22:00, porch light off" } });
  check((200 == s9) && (a9["rule"]["at"] == "22:00"), "rule in a fenced answer: " + a9.dump());
  auto [s10, a10] = api.call("POST", "/api/rules",
                             { { "rule", { { "when", { { "source", "garage" }, { "below", 3 } } }, { "then", { "garage heater on" } } } } });
  check((201 == s10) && (a10["when"]["source"] == "garage temperature"), "rule as JSON: " + a10.dump());
  auto [s11, a11] = api.call("POST", "/api/rules", { { "text", "door rule" } });
  check((201 == s11) && (a11["rule"]["name"] == "door light"), "rule from /api/rules text");
  auto [s12, a12] = api.call("POST", "/api/rules", { { "rule", { { "when", { { "source", "attic" } } }, { "then", { "x" } } } } });
  check((400 == s12) && (a12["error"].get<std::string>().find("no source 'attic'") != std::string::npos), "a wrong rule");
  check(200 == api.call("DELETE", "/api/rules/r4").first, "delete");
  check(404 == api.call("DELETE", "/api/rules/r4").first, "deleted");

  // An empty rule from a small model is no rule
  auto [s13, a13] = api.call("POST", "/api/ask", { { "text", "What do you think?" } });
  check((200 == s13) && a13["rule"].is_null() && a13["errors"].empty(), "empty rule: " + a13.dump());

  // No JSON, twice: the question fails
  auto [s14, a14] = api.call("POST", "/api/ask", { { "text", "Sing" } });
  check((502 == s14) && (a14["error"].get<std::string>().find("did not answer with JSON") != std::string::npos), "no JSON");

  // Run an action directly, and its checks
  auto [s15, a15] = api.call("POST", "/api/run", { { "name", "living room lights" }, { "params", { { "level", 101 } } } });
  check((400 == s15) && a15["done"].empty(), "run: out of range");
  auto [s16, a16] = api.call("POST", "/api/run", { { "name", "porch light on" } });
  check((200 == s16), "run");
  ev = readEvent(d);
  check((ev.vscp_type == VSCP_TYPE_CONTROL_TURNON) && (dataOf(ev) == std::vector<uint8_t>{ 0, 1, 2 }), "run sends");

  // A report: the model writes it, the webhook gets it, an alarm event goes out
  auto [s17, a17] = api.call("POST", "/api/reports/run");
  check((200 == s17) && (a17["summary"] == "The living room was warm in the afternoon.") && (a17["unusual"] == true), "report");
  check(!hook.requests().empty() && (hook.requests()[0].path == "/report") && (hook.requests()[0].headers["x-test"] == "1") &&
          (json::parse(hook.requests()[0].body)["notes"][0] == "The door opened twice."),
        "webhook");
  ev = readEvent(d);
  check((ev.vscp_class == VSCP_CLASS1_ALARM) && (ev.vscp_type == VSCP_TYPE_ALARM_ALARM), "alarm event for an unusual report");
  dataOf(ev);
  auto [s18, a18] = api.call("GET", "/api/reports");
  check((200 == s18) && (1 == a18.size()), "reports list");

  // Its own events come back from the daemon: not news
  const uint64_t before = d.stats().received.load();
  testutil::TestEvent own(VSCP_CLASS1_CONTROL, VSCP_TYPE_CONTROL_TURNON, { 0, 1, 1 });
  vscpEvent* p = const_cast<vscpEvent*>(own.get());
  const GuidPattern g = parseGuidPattern(kGuid);
  std::memcpy(p->GUID, g.guid, 16);
  d.write(p);
  check(d.stats().received.load() == before, "own events are left out");

  check(404 == api.call("GET", "/api/nothing").first, "not found");
  check(400 == api.call("POST", "/api/ask", { { "text", "" } }).first, "empty question");
  d.close();

  // The rules are in the file
  DriverConfig again = cfg;
  Rules rules(again);
  rules.load();
  check(3 == rules.list().size(), "rules file after close");
}

void
testOllamaAndToken(const char* path, const std::string& folder)
{
  mock::HttpServer llm;
  llm.respond([](const mock::HttpServer::Request& r) { return model(r, true); });
  DriverConfig cfg  = baseConfig(path, llm.url(), folder);
  cfg.llm.api       = "ollama";
  cfg.llm.keepAlive = "10m";
  cfg.http.token    = "s3cret";
  cfg.rules.file.clear();
  LlmDriver d;
  d.open(cfg, kGuid);
  Api api{ "http://127.0.0.1:" + std::to_string(d.httpPort()), "" };
  check(401 == api.call("GET", "/api/status").first, "token needed");
  api.token = "wrong";
  check(401 == api.call("GET", "/api/status").first, "wrong token");
  api.token = "s3cret";
  check(200 == api.call("GET", "/api/status").first, "token");
  auto [s1, a1] = api.call("POST", "/api/ask", { { "text", "Turn on the hall light" } });
  check((200 == s1) && (a1["done"] == json::array({ "hall light on" })), "Ollama: " + a1.dump());
  bool chat = false;
  for (const auto& r : llm.requests()) {
    if (r.path == "/api/chat") {
      const json b = json::parse(r.body);
      chat = (b["stream"] == false) && b["format"].is_object() && (b["keep_alive"] == "10m") &&
             (b["options"]["num_ctx"] == 8192) && (b["model"] == "test-model");
    }
  }
  check(chat, "the Ollama request");
  vscpEvent ev = readEvent(d);
  check(ev.vscp_type == VSCP_TYPE_CONTROL_TURNON, "Ollama: sent");
  dataOf(ev);
  d.close();
}

void
testModelDown(const char* path, const std::string& folder)
{
  int port = 0;
  const int fd = mock::listenLocal(port);
  ::close(fd); // Nobody listens there now
  DriverConfig cfg = baseConfig(path, "http://127.0.0.1:" + std::to_string(port), folder);
  cfg.llm.timeout  = 2;
  cfg.rules.file.clear();
  cfg.http.webPage = false;
  LlmDriver d;
  d.open(cfg, kGuid); // Opens: the model may start after the daemon
  Api api{ "http://127.0.0.1:" + std::to_string(d.httpPort()), "" };
  auto [s1, a1] = api.call("POST", "/api/ask", { { "text", "Turn on the hall light" } });
  check((502 == s1) && a1.contains("error"), "model down: " + a1.dump());
  check(404 == getPage(api.base + "/").status, "web-page off");
  // A report still comes, from the findings
  const Report r = d.reportNow();
  check(!r.error.empty() && !r.summary.empty(), "a report without the model");
  d.close();
}

} // namespace

int
main(int argc, char** argv)
{
  if (argc < 2) {
    std::fprintf(stderr, "Usage: test_driver <examples/home/vscpl2drv-llm.json>\n");
    return 2;
  }
  std::signal(SIGPIPE, SIG_IGN);
  testutil::TempDir dir("vscpl2drv-llm-driver");
  testOpenAi(argv[1], dir.path());
  testOllamaAndToken(argv[1], dir.path());
  testModelDown(argv[1], dir.path());
  return testutil::result("test_driver");
}
