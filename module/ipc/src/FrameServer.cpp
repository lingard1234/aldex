#include "aldex/ipc/FrameServer.hpp"

#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <bit>
#include <cerrno>
#include <system_error>

namespace aldex::ipc {
namespace {

// Linux takes "no SIGPIPE" per send, macOS per socket.
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

void enable(int fd, int level, int option) {
  const int on = 1;
  ::setsockopt(fd, level, option, &on, sizeof(on));
}

bool setNonBlocking(int fd) { return ::fcntl(fd, F_SETFL, O_NONBLOCK) == 0; }

}  // namespace

FrameServer::FrameServer(std::uint16_t port) : listener_(::socket(AF_INET, SOCK_STREAM, 0)) {
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  auto* raw = std::bit_cast<sockaddr*>(&addr);
  socklen_t size = sizeof(addr);
  if (listener_ >= 0) enable(listener_, SOL_SOCKET, SO_REUSEADDR);
  if (listener_ < 0 || ::bind(listener_, raw, size) != 0 || ::listen(listener_, 1) != 0 ||
      !setNonBlocking(listener_) || ::getsockname(listener_, raw, &size) != 0) {
    const int error = errno;
    if (listener_ >= 0) ::close(listener_);
    throw std::system_error(error, std::generic_category(), "port " + std::to_string(port));
  }
  port_ = ntohs(addr.sin_port);
}

FrameServer::~FrameServer() {
  dropClient();
  ::close(listener_);
}

void FrameServer::acceptClient() {
  const int fd = ::accept(listener_, nullptr, nullptr);
  if (fd < 0) return;
  dropClient();  // a restarted CTC replaces its old connection
  if (!setNonBlocking(fd)) {
    ::close(fd);
    return;
  }
  enable(fd, IPPROTO_TCP, TCP_NODELAY);
#ifdef SO_NOSIGPIPE
  enable(fd, SOL_SOCKET, SO_NOSIGPIPE);
#endif
  client_ = fd;
  ++connections_;
}

void FrameServer::dropClient() {
  if (client_ >= 0) ::close(client_);
  client_ = -1;
  reader_ = {};
}

void FrameServer::service(const Handler& handler) {
  acceptClient();
  if (client_ < 0) return;

  std::array<std::uint8_t, 4096> chunk{};
  const ssize_t size = ::recv(client_, chunk.data(), chunk.size(), 0);
  if (size == 0 || (size < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
    dropClient();
    return;
  }
  if (size > 0) reader_.append(std::span(chunk).first(static_cast<std::size_t>(size)));

  while (const auto frame = reader_.next()) {
    if (const Bytes reply = handler(*frame); !reply.empty()) send(reply);
  }
  if (reader_.broken()) dropClient();
}

void FrameServer::send(const Bytes& bytes) {
  if (client_ < 0) return;
  const ssize_t sent = ::send(client_, bytes.data(), bytes.size(), kSendFlags);
  if (sent != static_cast<ssize_t>(bytes.size())) dropClient();
}

}  // namespace aldex::ipc
