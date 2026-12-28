// mockservers.h
//
// A small HTTP server for the tests (POSIX) on 127.0.0.1 that records what it
// gets: the model server (Ollama or OpenAI API) and the report webhook.
//

#ifndef VSCPL2DRV_LLM_MOCKSERVERS_H
#define VSCPL2DRV_LLM_MOCKSERVERS_H

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <functional>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0 // macOS: SIGPIPE is ignored by the tests instead
#endif

namespace mock {

/// A listening socket on 127.0.0.1, any free port
inline int
listenLocal(int& port)
{
  int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  sockaddr_in a{};
  a.sin_family      = AF_INET;
  a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  a.sin_port        = 0;
  ::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof(a));
  socklen_t len = sizeof(a);
  getsockname(fd, reinterpret_cast<sockaddr*>(&a), &len);
  port = ntohs(a.sin_port);
  ::listen(fd, 16);
  return fd;
}

inline bool
readLine(int fd, std::string& buf, std::string& line, int timeoutMs = 5000)
{
  for (;;) {
    const size_t nl = buf.find("\r\n");
    if (std::string::npos != nl) {
      line = buf.substr(0, nl);
      buf.erase(0, nl + 2);
      return true;
    }
    pollfd p{ fd, POLLIN, 0 };
    if (::poll(&p, 1, timeoutMs) <= 0) {
      return false;
    }
    char tmp[4096];
    const ssize_t n = ::recv(fd, tmp, sizeof(tmp), 0);
    if (n <= 0) {
      return false;
    }
    buf.append(tmp, static_cast<size_t>(n));
  }
}

inline void
sendAll(int fd, const std::string& s)
{
  size_t done = 0;
  while (done < s.size()) {
    const ssize_t n = ::send(fd, s.data() + done, s.size() - done, MSG_NOSIGNAL);
    if (n <= 0) {
      return;
    }
    done += static_cast<size_t>(n);
  }
}

class HttpServer {
public:
  struct Request {
    std::string method, path, body;
    std::map<std::string, std::string> headers; ///< Lower case names
  };

  HttpServer()
  {
    m_fd     = listenLocal(m_port);
    m_thread = std::thread([this] { run(); });
  }
  ~HttpServer()
  {
    m_stop = true;
    ::shutdown(m_fd, SHUT_RDWR);
    ::close(m_fd);
    m_thread.join();
  }
  std::string url(void) const { return "http://127.0.0.1:" + std::to_string(m_port); }

  /// The answer to the next requests
  void respond(int status, const std::string& body)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_status = status;
    m_body   = body;
    m_fn     = nullptr;
  }
  /// Answers made from each request (status, body)
  using Responder = std::function<std::pair<int, std::string>(const Request&)>;
  void respond(Responder fn)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_fn = std::move(fn);
  }
  std::vector<Request> requests(void)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_requests;
  }
  void clear(void)
  {
    std::lock_guard<std::mutex> lk(m_mutex);
    m_requests.clear();
  }

private:
  void run(void)
  {
    while (!m_stop) {
      pollfd p{ m_fd, POLLIN, 0 };
      if (::poll(&p, 1, 100) <= 0) {
        continue;
      }
      const int c = ::accept(m_fd, nullptr, nullptr);
      if (c < 0) {
        continue;
      }
      handle(c);
      ::close(c);
    }
  }
  void handle(int c)
  {
    std::string buf, line;
    Request req;
    if (!readLine(c, buf, line)) {
      return;
    }
    const size_t s1 = line.find(' '), s2 = line.find(' ', s1 + 1);
    req.method      = line.substr(0, s1);
    req.path        = line.substr(s1 + 1, s2 - s1 - 1);
    while (readLine(c, buf, line) && !line.empty()) {
      const size_t colon = line.find(':');
      std::string name   = line.substr(0, colon);
      for (auto& ch : name) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
      }
      std::string value = line.substr(colon + 1);
      value.erase(0, value.find_first_not_of(' '));
      req.headers[name] = value;
    }
    const size_t length = req.headers.count("content-length") ? std::stoul(req.headers["content-length"]) : 0;
    while (buf.size() < length) {
      char tmp[4096];
      const ssize_t n = ::recv(c, tmp, sizeof(tmp), 0);
      if (n <= 0) {
        break;
      }
      buf.append(tmp, static_cast<size_t>(n));
    }
    req.body = buf.substr(0, length);
    int status;
    std::string body;
    Responder fn;
    {
      std::lock_guard<std::mutex> lk(m_mutex);
      m_requests.push_back(req);
      status = m_status;
      body   = m_body;
      fn     = m_fn;
    }
    if (fn) {
      const auto r = fn(req);
      status       = r.first;
      body         = r.second;
    }
    sendAll(c, "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Type: application/json\r\nContent-Length: " +
                 std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
  }

  int m_fd   = -1;
  int m_port = 0;
  std::atomic<bool> m_stop{ false };
  std::thread m_thread;
  std::mutex m_mutex;
  int m_status       = 200;
  std::string m_body = "{\"ok\":true}";
  std::vector<Request> m_requests;
  Responder m_fn;
};

} // namespace mock

#endif
