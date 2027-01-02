#include "aldex/ipc/FrameServer.hpp"

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <bit>

using namespace aldex::ipc;

namespace {

class Client {
public:
  explicit Client(std::uint16_t port) : fd_(::socket(AF_INET, SOCK_STREAM, 0)) {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    connected_ = ::connect(fd_, std::bit_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
    const timeval timeout{.tv_sec = 2, .tv_usec = 0};
    ::setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  }
  ~Client() { ::close(fd_); }
  Client(const Client&) = delete;
  Client& operator=(const Client&) = delete;
  Client(Client&&) = delete;
  Client& operator=(Client&&) = delete;

  [[nodiscard]] bool connected() const { return connected_; }
  void send(const Bytes& bytes) const { ::send(fd_, bytes.data(), bytes.size(), 0); }
  // Empty when the server closed the connection.
  [[nodiscard]] Bytes receive() const {
    std::array<std::uint8_t, 256> chunk{};
    const ssize_t size = ::recv(fd_, chunk.data(), chunk.size(), 0);
    EXPECT_GE(size, 0) << "timed out: neither data nor a closed connection";
    return size > 0 ? Bytes(chunk.begin(), chunk.begin() + size) : Bytes{};
  }

private:
  int fd_;
  bool connected_ = false;
};

const FrameServer::Handler kIgnore = [](const Frame&) { return Bytes{}; };

}  // namespace

TEST(FrameServer, RepliesToTheClient) {
  FrameServer server(0);
  const Client client(server.port());
  ASSERT_TRUE(client.connected());
  client.send({6, 0, 0, 0, 1, 0, 9, 0, 0, 0});

  Bytes reply;
  // Loopback delivery is not instant on every system, so give it some rounds.
  for (int i = 0; i < 1000 && reply.empty(); ++i) {
    server.service([&](const Frame& frame) {
      reply = encode(frame.seq, ReplyMsg{.accepted = true, .reason = "NONE"});
      return reply;
    });
    ::usleep(1000);
  }
  ASSERT_FALSE(reply.empty());
  EXPECT_EQ(client.receive(), reply);
}

TEST(FrameServer, NewClientReplacesTheOldOne) {
  FrameServer server(0);
  EXPECT_FALSE(server.connected());
  const Client first(server.port());
  server.service(kIgnore);
  EXPECT_EQ(server.connections(), 1U);
  const Client second(server.port());
  server.service(kIgnore);
  EXPECT_TRUE(server.connected());
  EXPECT_EQ(server.connections(), 2U);
  server.send({1, 2, 3});
  EXPECT_TRUE(first.receive().empty());
  EXPECT_EQ(second.receive(), (Bytes{1, 2, 3}));
}

TEST(FrameServer, SendWithoutClientDoesNothing) {
  FrameServer server(0);
  server.send({1, 2, 3});
  server.service(kIgnore);
}
