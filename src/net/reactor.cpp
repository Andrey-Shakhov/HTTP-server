#include "net/reactor.hpp"
#include "http/parser.hpp"
#include "http/response.hpp"
#include "http/router.hpp"
#include <cerrno>
#include <csignal>
#include <iostream>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>
#include <sys/epoll.h>
namespace net {

volatile std::sig_atomic_t stop = 0;

void signal_handler(int signal) { stop = signal; }

void InstallSignalHandler() {
  struct sigaction sa{};
  sa.sa_handler = signal_handler;
  sigemptyset(&sa.sa_mask);
  sa.sa_flags = 0;
  if (sigaction(SIGINT, &sa, nullptr) == -1 ||
      sigaction(SIGTERM, &sa, nullptr) == -1) {
    perror("sigaction");
    exit(1);
  }
}


Server::Server(server::Config config, const http::Router &router)
    : config_(config), router_(router) {}

Server::~Server(){
  Clean();
}

void Server::Run() {
  InstallSignalHandler();
  int listener_fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
  int yes = 1;
  if (setsockopt(listener_fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(int)) ==
      -1) {
    perror("setsockopt");
    exit(1);
  }
  struct sockaddr_in address;
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = INADDR_ANY;
  address.sin_port = htons(config_.port);
  if (bind(listener_fd, (struct sockaddr *)&address, sizeof(address)) == -1) {
    perror("bind");
    exit(1);
  }
  if (listen(listener_fd, SOMAXCONN) == -1) {
    perror("listen");
    exit(1);
  }
  epoll_fd = epoll_create1(EPOLL_CLOEXEC);
  if (epoll_fd == -1){
    perror("epoll");
    exit(1);
  }
  if (SetEvents(listener_fd, EPOLL_CTL_ADD, EPOLLIN) == -1){
    perror("epoll ctl");
    exit(1);
  }

  std::cout << "Listening on port: " << config_.port << '\n';
  epoll_event events[256];
  while (!stop) {
  int count = epoll_wait(epoll_fd, events, 256, 1000);
  if (count==-1){
    if (errno==EINTR) continue;
    perror("epoll wait");
    exit(1);
  }
  for (int i=0; i<count && !stop; i++){
    int fd = events[i].data.fd;
    std::uint32_t flags = events[i].events;
    if (fd==listener_fd){
      if (flags & EPOLLIN){
        AcceptClient();
      }
      else if (flags & (EPOLLERR | EPOLLHUP)){
        perror("listener error");
        exit(1);
      }
      continue;
    }
    if (!clients_.contains(fd)) continue;
    if (flags & (EPOLLERR | EPOLLHUP)) CloseClient(fd);
    else if(flags & EPOLLOUT) WriteClient(fd);
    else if(flags & (EPOLLIN | EPOLLRDHUP)) ReadClient(fd);

  }
  }
  Clean();
  if (stop == SIGINT) {
    std::cout << "\nSIGINT received\n";
  } else if (stop == SIGTERM) {
    std::cout << "\nSIGTERM received\n";
  }
}

int Server::SetEvents(int fd, int operation, std::uint32_t events){
  epoll_event event{};
  event.events = events;
  event.data.fd = fd;
  return epoll_ctl(epoll_fd, operation, fd, &event);
}

void Server::AcceptClient(){
  int fd = accept4(listener_fd, nullptr, nullptr, SOCK_NONBLOCK);
  if (fd == -1) {
    if (errno == EAGAIN || errno==EINTR || errno==EWOULDBLOCK) return;
    perror("accept");
    exit(1);
  }
  try{
    clients_.try_emplace(fd);
  }
  catch (...){
    close(fd);
    throw;
  }
  if (SetEvents(fd, EPOLL_CTL_ADD, EPOLLIN | EPOLLRDHUP) == -1){
    perror("epoll ctl");
    CloseClient(fd);
  }
}

void Server::ReadClient(int fd){
  Connection& connection = clients_.at(fd);
  char chunk[4096];
  ssize_t received  = recv(fd, chunk, sizeof(chunk),0);
  if (received==0){
    CloseClient(fd);
    return;
  }
  if (received==-1){
    if (errno == EAGAIN || errno==EINTR || errno==EWOULDBLOCK) return;
    CloseClient(fd);
  }
  connection.input.append(chunk, received);
  PrepareResponse(connection);
  if (!connection.output.empty()){
    if (SetEvents(fd, EPOLL_CTL_MOD, EPOLLOUT)==-1) CloseClient(fd);
  }
}



}