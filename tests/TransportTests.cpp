//
// Created by PinkySmile on 11/12/2026.
//

#include <chrono>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include <gtest/gtest.h>
#include "Network/Transport/ITransport.hpp"
#include "Network/Transport/MatchTransport.hpp"
#include "Network/Transport/PeerLink.hpp"
#include "Network/Transport/UdpFrame.hpp"

namespace {
	std::vector<char> bytes(const char *text)
	{
		return {text, text + std::strlen(text)};
	}

	class QueuePipe : public ITransport {
	public:
		std::deque<std::vector<char>> inbox;

		size_t send(const void *packet, size_t size) override
		{
			this->inbox.emplace_back(static_cast<const char *>(packet), static_cast<const char *>(packet) + size);
			return size;
		}

		size_t receive(void *packet, size_t size) override
		{
			if (this->inbox.empty())
				return 0;

			const std::vector<char> &front = this->inbox.front();

			if (front.size() > size)
				return 0;
			std::memcpy(packet, front.data(), front.size());

			size_t received = front.size();

			this->inbox.pop_front();
			return received;
		}
	};
}

TEST(Transport, FragmentsRoundTripAndDropsIncomplete)
{
	Netplay::UdpReassembler sender;
	Netplay::UdpReassembler receiver;
	std::vector<char> payload(2500, 'a');
	std::vector<std::vector<char>> frames = sender.encode(9, payload.data(), payload.size());

	ASSERT_GE(frames.size(), 2u);
	for (const std::vector<char> &frame : frames) {
		Netplay::UdpView view = Netplay::udpParse(frame.data(), frame.size());

		ASSERT_TRUE(view.ok);
		EXPECT_EQ(view.kind, Netplay::UdpKind::Data);
		receiver.push(view);
	}

	std::vector<char> out;

	ASSERT_TRUE(receiver.take(out));
	EXPECT_EQ(out, payload);

	frames = sender.encode(9, payload.data(), payload.size());
	ASSERT_GE(frames.size(), 2u);
	receiver.push(Netplay::udpParse(frames[0].data(), frames[0].size()));
	receiver.expire(sf::Time::Zero);
	EXPECT_FALSE(receiver.take(out));
}

TEST(Transport, PeerLinkPicksTheFasterPathAndReadsEveryPath)
{
	Netplay::PeerLink link(7);
	std::vector<std::vector<char>> tcp;
	std::vector<std::vector<char>> relay;

	link.setPath(Netplay::PeerLink::Kind::TcpRelay, [&](const void *data, size_t size) {
		tcp.emplace_back(static_cast<const char *>(data), static_cast<const char *>(data) + size);
	});
	link.setPath(Netplay::PeerLink::Kind::UdpRelay, [&](const void *data, size_t size) {
		relay.emplace_back(static_cast<const char *>(data), static_cast<const char *>(data) + size);
	});
	link.update();
	ASSERT_FALSE(tcp.empty());
	ASSERT_FALSE(relay.empty());

	auto ack = [](const std::vector<char> &probe) {
		Netplay::UdpView view = Netplay::udpParse(probe.data(), probe.size());

		EXPECT_TRUE(view.ok);
		return Netplay::udpProbe(7, view.seq, view.path, true);
	};
	std::vector<char> tcpAck = ack(tcp.back());

	link.receiveFrame(Netplay::PeerLink::Kind::TcpRelay, tcpAck.data(), tcpAck.size(), nullptr, 0);
	std::this_thread::sleep_for(std::chrono::milliseconds(30));

	std::vector<char> relayAck = ack(relay.back());

	link.receiveFrame(Netplay::PeerLink::Kind::UdpRelay, relayAck.data(), relayAck.size(), nullptr, 0);
	EXPECT_EQ(link.pathName(), "tcp-relay");
	EXPECT_LT(link.pathRttMs(), 15.f);

	Netplay::UdpReassembler messages;
	std::vector<char> payload = bytes("from-relay");
	std::vector<std::vector<char>> data = messages.encode(7, payload.data(), payload.size());

	ASSERT_EQ(data.size(), 1u);
	link.receiveFrame(Netplay::PeerLink::Kind::UdpRelay, data[0].data(), data[0].size(), nullptr, 0);

	char buffer[32];
	size_t got = link.receive(buffer, sizeof(buffer));

	ASSERT_EQ(got, payload.size());
	EXPECT_EQ(std::string(buffer, got), "from-relay");

	std::this_thread::sleep_for(std::chrono::milliseconds(2100));
	link.update();
	EXPECT_FALSE(link.alive(Netplay::PeerLink::Kind::UdpRelay));
	EXPECT_EQ(link.pathName(), "tcp-relay");
}

TEST(Transport, ASmallRttGapDoesNotStealThePath)
{
	EXPECT_FALSE(Netplay::lowerPathWins(20.f, 18.f));
	EXPECT_TRUE(Netplay::lowerPathWins(20.f, 10.f));
	EXPECT_FALSE(Netplay::lowerPathWins(10.f, 8.f));
}

TEST(Transport, LowerPathWinsAtTheThreshold)
{
	EXPECT_TRUE(Netplay::lowerPathWins(40.f, 36.f));
	EXPECT_FALSE(Netplay::lowerPathWins(40.f, 37.f));
}

TEST(Transport, MatchTransportKeepsCurrentMatchAndDropsOthers)
{
	auto pipe = std::make_shared<QueuePipe>();
	Netplay::MatchTransport current(pipe, 2);
	Netplay::MatchTransport previous(pipe, 1);
	const char payload[] = "ready";
	size_t payloadSize = std::strlen(payload);
	char buffer[32];

	ASSERT_EQ(current.send(payload, payloadSize), payloadSize);
	size_t got = current.receive(buffer, sizeof(buffer));

	ASSERT_EQ(got, payloadSize);
	EXPECT_EQ(std::string(buffer, got), "ready");

	ASSERT_EQ(previous.send(payload, payloadSize), payloadSize);
	pipe->inbox.emplace_back(3, 'x');
	ASSERT_EQ(current.send(payload, payloadSize), payloadSize);
	got = current.receive(buffer, sizeof(buffer));
	ASSERT_EQ(got, payloadSize);
	EXPECT_EQ(std::string(buffer, got), "ready");
	EXPECT_EQ(current.receive(buffer, sizeof(buffer)), 0u);
}
