#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "netplay_packets.h"
#include "netplay_lockstep.h"

using namespace eog_netplay;

static void test_packets() {
    uint8_t buf[kMaxPacketBytes]{};

    HelloPacket h{};
    h.rom_hash = 0x0123456789ABCDEFULL;
    h.client_id = 0xDEADBEEFu;
    std::snprintf(h.name, sizeof(h.name), "Bond3DS");
    size_t n = encode_hello(h, buf, sizeof(buf));
    assert(n > 0);
    HelloPacket h2{};
    assert(decode_hello(buf, n, h2));
    assert(h2.rom_hash == h.rom_hash && h2.client_id == h.client_id);
    assert(std::strcmp(h2.name, "Bond3DS") == 0);

    WelcomePacket w{0xDEADBEEFu, 2, 4, 3, 1};
    n = encode_welcome(w, buf, sizeof(buf));
    assert(n > 0);
    WelcomePacket w2{};
    assert(decode_welcome(buf, n, w2));
    assert(w2.assigned_port == 2 && w2.player_count == 4 && w2.input_delay == 3);

    StartMatchPacket sm{3, 2, 0x07, 5, 1, 2, 0, 0x12345678u};
    n = encode_start_match(sm, buf, sizeof(buf));
    assert(n > 0);
    StartMatchPacket sm2{};
    assert(decode_start_match(buf, n, sm2));
    assert(sm2.player_count == 3 && sm2.input_delay == 2 && sm2.stage == 5 && sm2.scenario == 1 && sm2.game_length == 2 && sm2.rng_seed == 0x12345678u);

    InputsPacket ip{};
    ip.port = 1;
    ip.first_read = 42;
    ip.count = 3;
    ip.pads[0] = Pad{0x8000, 12, -34, 5, -6, 10, -20, 3, 0};
    ip.pads[1] = Pad{0x4000, -50, 70, -1, 2, 0, 4, 1, 0};
    ip.pads[2] = Pad{0x0001, 0, 0, 0, 0, 0, 0, 0, 0};
    n = encode_inputs(ip, buf, sizeof(buf));
    assert(n > 0 && n <= kMaxPacketBytes);
    InputsPacket ip2{};
    assert(decode_inputs(buf, n, ip2));
    assert(ip2.port == 1 && ip2.first_read == 42 && ip2.count == 3);
    assert(ip2.pads[0] == ip.pads[0] && ip2.pads[1] == ip.pads[1] && ip2.pads[2] == ip.pads[2]);

    buf[n - 1] ^= 1;
    assert(!decode_inputs(buf, n - 1, ip2));

    StateSyncPacket ss{};
    ss.read = 1234;
    ss.player_count = 2;
    ss.players[0] = PlayerStateSync{1532.5f, -100.0f, -2211.25f, 1805, 25, 0, 12, {0, 2, 0, 0}};
    ss.players[1] = PlayerStateSync{1791.0f, -100.0f, -2000.0f, -450, 100, 1, 7, {3, 0, 0, 0}};
    n = encode_state_sync(ss, buf, sizeof(buf));
    assert(n > 0 && n <= kMaxPacketBytes);
    StateSyncPacket ss2{};
    assert(decode_state_sync(buf, n, ss2));
    assert(ss2.read == 1234 && ss2.player_count == 2);
    assert(ss2.players[0].x == 1532.5f && ss2.players[0].health_pct == 25 && ss2.players[0].weapon_right == 12 && ss2.players[0].kills[1] == 2);
    assert(ss2.players[1].yaw_deg10 == -450 && ss2.players[1].dead == 1 && ss2.players[1].weapon_right == 7 && ss2.players[1].kills[0] == 3);
}

static void test_lockstep_four_players_with_loss() {
    constexpr int N = 4;
    constexpr int kDelay = 3;
    constexpr int kFrames = 120;

    LockstepEngine peers[N];
    for (int p = 0; p < N; ++p) peers[p].start(p, N, kDelay);

    std::vector<std::array<Pad, kMaxPlayers>> history(kFrames);

    for (int f = 0; f < kFrames; ++f) {
        std::vector<InputsPacket> wire;
        for (int p = 0; p < N; ++p) {
            Pad local{};
            local.button = (uint16_t)((p + 1) * 0x100u + (uint16_t)f);
            local.stick_x = (int8_t)((f + p * 7) % 80 - 40);
            local.stick_y = (int8_t)((f * 3 - p * 11) % 80 - 40);
            local.move_x = (int8_t)(p - 2);
            local.touch_dx = (int8_t)(f & 7);
            local.actions = (uint8_t)(f & 3);
            wire.push_back(peers[p].push_local_input(local));
        }

        for (int p = 0; p < N; ++p) {
            for (int dst = 0; dst < N; ++dst) {
                if (dst == p) continue;
                if ((f + p + dst) % 4 == 0) continue; // drop 25% of packets
                uint8_t raw[kMaxPacketBytes]{};
                size_t len = encode_inputs(wire[p], raw, sizeof(raw));
                InputsPacket decoded{};
                assert(decode_inputs(raw, len, decoded));
                peers[dst].on_remote_inputs(decoded);
            }
        }

        for (int p = 0; p < N; ++p) {
            assert(peers[p].ready_to_advance());
            Pad out[kMaxPlayers]{};
            assert(peers[p].pop_frame(out));
            if (p == 0) {
                for (int q = 0; q < kMaxPlayers; ++q) history[f][q] = out[q];
            } else {
                for (int q = 0; q < kMaxPlayers; ++q) assert(out[q] == history[f][q]);
            }
        }
    }

    peers[0].mark_peer_left(2);
    peers[1].mark_peer_left(2);
    peers[3].mark_peer_left(2);
    for (int p : {0, 1, 3}) {
        Pad local{(uint16_t)(0x5500 + p), 5, 5, 0, 0, 0, 0, 0, 0};
        InputsPacket pkt = peers[p].push_local_input(local);
        for (int dst : {0, 1, 3}) {
            if (dst != p) peers[dst].on_remote_inputs(pkt);
        }
    }
    for (int p : {0, 1, 3}) {
        assert(peers[p].ready_to_advance());
        Pad out[kMaxPlayers]{};
        assert(peers[p].pop_frame(out));
        assert(out[2] == Pad{});
    }
}

int main() {
    test_packets();
    test_lockstep_four_players_with_loss();
    std::printf("PASS netplay: packet roundtrip, 4-player lockstep with 25%% packet loss, disconnect recovery\n");
    return 0;
}
