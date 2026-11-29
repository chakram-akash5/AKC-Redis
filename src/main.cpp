#include <iostream>
#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <thread>
#include <chrono>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <unistd.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <deque>



using Clock = std::chrono::steady_clock;

struct Entry {
  std::string value;
  bool has_expiry = false;
  Clock::time_point expires_at;
};

std::unordered_map<std::string, Entry> store;
std::mutex store_mutex;

std::unordered_map<std::string, std::deque<std::string>> lists;

std::string to_upper(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return std::toupper(c); });
  return s;
}

bool is_expired(const Entry& e) {
  return e.has_expiry && Clock::now() >= e.expires_at;
}

bool parse_command(const std::string& s, std::vector<std::string>& args) {
  if (s.empty() || s[0] != '*') return false;

  size_t end = s.find("\r\n");
  if (end == std::string::npos) return false;
  int count = std::stoi(s.substr(1, end - 1));
  size_t pos = end + 2;

  for (int i = 0; i < count; i++) {
    if (pos >= s.size() || s[pos] != '$') return false;

    end = s.find("\r\n", pos);
    if (end == std::string::npos) return false;
    int len = std::stoi(s.substr(pos + 1, end - pos - 1));
    pos = end + 2;

    if (pos + len + 2 > s.size()) return false;
    args.push_back(s.substr(pos, len));
    pos += len + 2;
  }
  return true;
}

void handle_client(int client_fd) {
  char buffer[1024];
  while (true) {
    int n = recv(client_fd, buffer, sizeof(buffer), 0);
    if (n <= 0) break;

    std::string req(buffer, n);
    std::vector<std::string> args;
    if (!parse_command(req, args) || args.empty()) continue;

    std::string cmd = to_upper(args[0]);
    std::string resp;

    if (cmd == "PING") {
      resp = "+PONG\r\n";

    } else if (cmd == "ECHO" && args.size() >= 2) {
      resp = "$" + std::to_string(args[1].size()) + "\r\n" + args[1] + "\r\n";

    } else if (cmd == "SET" && args.size() >= 3) {
      bool nx = false, xx = false;
      Entry e;
      e.value = args[2];
      std::string err;

      for (size_t i = 3; i < args.size() && err.empty(); i++) {
        std::string opt = to_upper(args[i]);
        if (opt == "NX") {
          nx = true;
        } else if (opt == "XX") {
          xx = true;
        } else if ((opt == "PX" || opt == "EX") && i + 1 < args.size()) {
          try {
            long long v = std::stoll(args[++i]);
            if (v <= 0) {
              err = "-ERR invalid expire time in 'set' command\r\n";
            } else {
              e.has_expiry = true;
              e.expires_at = Clock::now() + (opt == "PX"
                  ? std::chrono::milliseconds(v)
                  : std::chrono::milliseconds(v * 1000));
            }
          } catch (...) {
            err = "-ERR value is not an integer or out of range\r\n";
          }
        } else {
          err = "-ERR syntax error\r\n";
        }
      }
      if (nx && xx) err = "-ERR syntax error\r\n";

      if (!err.empty()) {
        resp = err;
      } else {
        std::lock_guard<std::mutex> lock(store_mutex);
        auto it = store.find(args[1]);
        bool exists = (it != store.end() && !is_expired(it->second));

        if ((nx && exists) || (xx && !exists)) {
          resp = "$-1\r\n";
        } else {
          store[args[1]] = e;
          resp = "+OK\r\n";
        }
      }

    } else if (cmd == "GET" && args.size() >= 2) {
      std::lock_guard<std::mutex> lock(store_mutex);
      auto it = store.find(args[1]);
      if (it == store.end()) {
        resp = "$-1\r\n";
      } else if (is_expired(it->second)) {
        store.erase(it);
        resp = "$-1\r\n";
      } else {
        resp = "$" + std::to_string(it->second.value.size()) + "\r\n" +
               it->second.value + "\r\n";
      }
          } else if (cmd == "RPUSH" && args.size() >= 3) {
      std::string key = args[1];

      std::lock_guard<std::mutex> lock(store_mutex);

      for (size_t i = 2; i < args.size(); i++) {
        lists[key].push_back(args[i]);
      }

      int len = lists[key].size();

      resp = ":" + std::to_string(len) + "\r\n";

      } else if (cmd == "LRANGE" && args.size() >= 4) {
    std::string key = args[1];

    int start = std::stoi(args[2]);
    int stop = std::stoi(args[3]);

    std::lock_guard<std::mutex> lock(store_mutex);

    auto it = lists.find(key);

    std::vector<std::string> result;

    if (it != lists.end()) {
        auto& lst = it->second;

        int len = lst.size();

        if (start < 0) start = 0;
        if (stop >= len) stop = len - 1;

        for (int i = start; i <= stop && i < len; i++) {
            result.push_back(lst[i]);
        }
    }

    resp = "*" + std::to_string(result.size()) + "\r\n";

    for (auto& value : result) {
        resp += "$" + std::to_string(value.size()) + "\r\n";
        resp += value + "\r\n";
    }

    } else {
      resp = "-ERR unknown command\r\n";
    }

    send(client_fd, resp.c_str(), resp.size(), 0);
  }
  close(client_fd);
}

int main(int argc, char **argv) {
  std::cout << std::unitbuf;
  std::cerr << std::unitbuf;

  int server_fd = socket(AF_INET, SOCK_STREAM, 0);
  if (server_fd < 0) {
    std::cerr << "Failed to create server socket\n";
    return 1;
  }

  int reuse = 1;
  if (setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
    std::cerr << "setsockopt failed\n";
    return 1;
  }

  struct sockaddr_in server_addr{};
  server_addr.sin_family = AF_INET;
  server_addr.sin_addr.s_addr = INADDR_ANY;
  server_addr.sin_port = htons(6379);

  if (bind(server_fd, (struct sockaddr *) &server_addr, sizeof(server_addr)) != 0) {
    std::cerr << "Failed to bind to port 6379\n";
    return 1;
  }

  if (listen(server_fd, 5) != 0) {
    std::cerr << "listen failed\n";
    return 1;
  }

  std::cout << "Waiting for clients...\n";

  while (true) {
    int client_fd = accept(server_fd, nullptr, nullptr);
    if (client_fd < 0) continue;
    std::thread(handle_client, client_fd).detach();
  }

  close(server_fd);
  return 0;
}