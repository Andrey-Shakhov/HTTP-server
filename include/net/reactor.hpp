#pragma once
#include "http/router.hpp"
#include "server/config.hpp"
#include <string>
#include <unordered_map>
#include <cstdint>

namespace net {
class Server {
public:
  Server(server::Config config, const http::Router &router);
  void Run();
  ~Server() = default;

private:
  struct Connection
  {
    std::string input;
    std::string output;
    std::size_t sent=0;
    bool close_after_write = false;
  };
  void AcceptClient();
  void ReadClient(int fd);
  void WriteClient(int fd);
  void PrepareResponse(Connection& connection);
  void CloseClient(int fd);
  void Clean();
  int SetEvents(int fd, int operation, std::uint32_t events);
  server::Config config_;
  const http::Router &router_;
  int listener_fd =-1;
  int epoll_fd = -1;
  std::unordered_map<int, Connection> clients_;
};
} // namespace net
