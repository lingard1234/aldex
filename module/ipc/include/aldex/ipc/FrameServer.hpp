#pragma once
// Non-blocking TCP server for one client (the CTC), driven from the 10 ms loop: no extra thread,
// so the state machine needs no locks. Listens on the loopback interface only.

#include <cstdint>
#include <functional>

#include "aldex/ipc/Protocol.hpp"

namespace aldex::ipc {

class FrameServer {
public:
  // Returns the bytes to send back; empty for none.
  using Handler = std::function<Bytes(const Frame&)>;

  // Port 0 picks a free one. Throws std::system_error if the port cannot be opened.
  explicit FrameServer(std::uint16_t port);
  ~FrameServer();
  FrameServer(const FrameServer&) = delete;
  FrameServer& operator=(const FrameServer&) = delete;
  FrameServer(FrameServer&&) = delete;
  FrameServer& operator=(FrameServer&&) = delete;

  [[nodiscard]] std::uint16_t port() const noexcept { return port_; }

  // Clients accepted so far. A change means that the one now connected has received nothing yet.
  [[nodiscard]] std::uint32_t connections() const noexcept { return connections_; }
  [[nodiscard]] bool connected() const noexcept { return client_ >= 0; }

  // Accepts a waiting client and handles the frames received so far. Never waits.
  void service(const Handler& handler);
  // A client too slow to take the whole message is disconnected and has to reconnect.
  void send(const Bytes& bytes);

private:
  void acceptClient();
  void dropClient();

  int listener_ = -1;
  int client_ = -1;
  std::uint16_t port_ = 0;
  std::uint32_t connections_ = 0;
  FrameReader reader_;
};

}  // namespace aldex::ipc
