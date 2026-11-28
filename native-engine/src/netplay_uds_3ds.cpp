#include "netplay_uds_3ds.h"
#include "netplay_lockstep.h"
#include "netplay_packets.h"
#include "native_version.h"

#include <3ds.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

using namespace eog_netplay;

constexpr u32 kWlanCommId = 0x0E064D00u; // Matches Eyes of Gold Title ID low bits
constexpr u8 kWlanId8 = 0x01;
constexpr u8 kDataChannel = 1;
constexpr size_t kUdsSharedMemSize = 0x8000;
constexpr const char kPassphrase[] = "EoG3DSUDS";
constexpr u64 kResendIntervalMs = 20;
constexpr u64 kPeerTimeoutMs = 20000;

inline u64 now_ms() {
    return (svcGetSystemTick() * 1000ull) / SYSCLOCK_ARM11;
}

enum class LobbyMode : int {
    Off = 0,
    Hosting = 1,
    Scanning = 2,
    Joined = 3,
};

struct Session {
    LobbyMode mode = LobbyMode::Off;
    bool uds_inited = false;
    bool hosting = false;
    bool connected = false;
    bool match_active = false;
    udsBindContext bind{};
    bool bound = false;

    uint64_t rom_hash = 0;
    uint32_t rng_seed = 0;
    uint32_t last_started_seed = 0;
    uint32_t my_client_id = 0;
    int local_port = 0;
    int player_count = 1;
    int input_delay = kDefaultInputDelay;
    u16 port_node_id[kMaxPlayers]{};
    uint32_t port_client_id[kMaxPlayers]{};
    char names[kMaxPlayers][kMaxNameLen]{};
    uint8_t occupied_mask = 0;
    char local_name[kMaxNameLen]{};

    uint8_t last_stage = 0;
    uint8_t last_scenario = 0;
    uint8_t last_game_length = 0;
    uint8_t last_weapon_set = 0;
    u64 last_bcast_ms = 0;
    u64 last_scan_ms = 0;
    u64 last_hello_ms = 0;
    bool welcomed = false;
    void* scan_buf = nullptr;

    char value_text[32]{"Off"};
    char note_text[80]{"Wireless off."};

    LockstepEngine engine{};
    Pad synced_pads[kMaxPlayers]{};
    uint8_t prev_actions[kMaxPlayers]{};
    u64 last_peer_ms[kMaxPlayers]{};
    StateSyncPacket pending_state{};
    bool has_pending_state = false;
    uint32_t last_state_sent_read = UINT32_MAX;
};

Session g_sess;

uint64_t compute_rom_tag(const char* data_dir) {
    uint64_t h = 0xCBF29CE484222325ULL;
    auto mix = [&](const void* data, size_t len) {
        const auto* p = static_cast<const uint8_t*>(data);
        for (size_t i = 0; i < len; ++i) {
            h ^= p[i];
            h *= 0x100000001B3ULL;
        }
    };
    if (data_dir) {
        char path[512];
        std::snprintf(path, sizeof(path), "%s/native-game.dat", data_dir);
        FILE* f = std::fopen(path, "rb");
        if (f) {
            uint8_t buf[1024];
            size_t got = std::fread(buf, 1, sizeof(buf), f);
            if (got > 0) mix(buf, got);
            std::fclose(f);
        }
    }
    mix(NATIVE_RELEASE_TAG, std::strlen(NATIVE_RELEASE_TAG));
    return h;
}

void load_local_username(char out[kMaxNameLen]) {
    std::memset(out, 0, kMaxNameLen);
    udsNodeInfo info{};
    if (R_SUCCEEDED(udsGenerateNodeInfo(&info, nullptr))) {
        char tmp[16]{};
        if (R_SUCCEEDED(udsGetNodeInfoUsername(&info, tmp)) && tmp[0] != '\0') {
            std::snprintf(out, kMaxNameLen, "%s", tmp);
            return;
        }
    }
    std::snprintf(out, kMaxNameLen, "3DS");
}

void send_packet(u16 dst_node, const uint8_t* buf, size_t len) {
    if (!g_sess.bound || len == 0) return;
    const Result rc = udsSendTo(dst_node, kDataChannel, UDS_SENDFLAG_Default, buf, len);
    if (R_FAILED(rc) && (u32)rc != 0xC86113F0u) {
        std::fprintf(stderr, "netplay: udsSendTo(%04x) failed: %08lx\n", dst_node, (unsigned long)rc);
    }
}

void close_session(const char* note = nullptr) {
    if (g_sess.scan_buf) {
        std::free(g_sess.scan_buf);
        g_sess.scan_buf = nullptr;
    }
    if (g_sess.bound) {
        udsUnbind(&g_sess.bind);
        g_sess.bound = false;
    }
    if (g_sess.connected) {
        if (g_sess.hosting) udsDestroyNetwork();
        else udsDisconnectNetwork();
        g_sess.connected = false;
    }
    if (g_sess.uds_inited) {
        udsExit();
        g_sess.uds_inited = false;
    }
    g_sess.mode = LobbyMode::Off;
    g_sess.hosting = false;
    g_sess.match_active = false;
    g_sess.welcomed = false;
    g_sess.player_count = 1;
    g_sess.occupied_mask = 0;
    g_sess.engine.stop();
    std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "Off");
    std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "%s", note ? note : "Wireless off.");
}

bool ensure_uds_init() {
    if (g_sess.uds_inited) return true;
    g_sess.rom_hash = compute_rom_tag("sdmc:/3ds/eyes-of-gold-native-game");
    load_local_username(g_sess.local_name);
    const Result urc = udsInit(kUdsSharedMemSize, nullptr);
    if (R_FAILED(urc)) {
        std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "Error");
        std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "udsInit failed (0x%08lx). Turn Wi-Fi on.", (unsigned long)urc);
        return false;
    }
    g_sess.uds_inited = true;
    return true;
}

void start_host() {
    close_session();
    if (!ensure_uds_init()) return;

    udsNetworkStruct net{};
    udsGenerateDefaultNetworkStruct(&net, kWlanCommId, kWlanId8, kMaxPlayers);
    const Result rc = udsCreateNetwork(&net, kPassphrase, sizeof(kPassphrase),
                                       &g_sess.bind, kDataChannel, UDS_DEFAULT_RECVBUFSIZE);
    if (R_FAILED(rc)) {
        close_session();
        std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "Error");
        std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "Host failed (0x%08lx). Check Wi-Fi.", (unsigned long)rc);
        return;
    }
    g_sess.mode = LobbyMode::Hosting;
    g_sess.hosting = true;
    g_sess.connected = true;
    g_sess.bound = true;
    g_sess.local_port = 0;
    g_sess.player_count = 1;
    g_sess.occupied_mask = 1;
    std::memset(g_sess.names, 0, sizeof(g_sess.names));
    std::memset(g_sess.port_node_id, 0, sizeof(g_sess.port_node_id));
    std::memset(g_sess.port_client_id, 0, sizeof(g_sess.port_client_id));
    std::snprintf(g_sess.names[0], kMaxNameLen, "%s", g_sess.local_name);
    g_sess.port_node_id[0] = UDS_HOST_NETWORKNODEID;
    g_sess.port_client_id[0] = 1u;
    g_sess.last_bcast_ms = 0;
    std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "Host (1/4)");
    std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "Hosting room. Waiting for P2-P4 to join.");
}

void start_join() {
    close_session();
    if (!ensure_uds_init()) return;
    g_sess.scan_buf = std::malloc(0x4000);
    if (!g_sess.scan_buf) {
        close_session("Out of memory for UDS scan.");
        return;
    }
    g_sess.mode = LobbyMode::Scanning;
    g_sess.last_scan_ms = 0;
    std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "Join (Scan)");
    std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "Scanning for Host room...");
}

void broadcast_lobby_state(uint8_t started) {
    LobbyStatePacket pkt{};
    pkt.player_count = (uint8_t)g_sess.player_count;
    pkt.input_delay = (uint8_t)g_sess.input_delay;
    pkt.occupied_mask = g_sess.occupied_mask;
    pkt.started = started;
    pkt.stage = g_sess.last_stage;
    pkt.scenario = g_sess.last_scenario;
    pkt.game_length = g_sess.last_game_length;
    pkt.weapon_set = g_sess.last_weapon_set;
    for (int i = 0; i < kMaxPlayers; ++i) {
        pkt.client_ids[i] = g_sess.port_client_id[i];
        std::memcpy(pkt.names[i], g_sess.names[i], kMaxNameLen);
    }
    uint8_t raw[kMaxPacketBytes];
    const size_t n = encode_lobby_state(pkt, raw, sizeof(raw));
    send_packet(UDS_BROADCAST_NETWORKNODEID, raw, n);
}

void begin_lockstep_match() {
    g_sess.match_active = true;
    g_sess.has_pending_state = false;
    g_sess.last_state_sent_read = UINT32_MAX;
    g_sess.engine.start(g_sess.local_port, g_sess.player_count, g_sess.input_delay);
    for (auto& p : g_sess.synced_pads) p = Pad{};
    std::memset(g_sess.prev_actions, 0, sizeof(g_sess.prev_actions));
    const u64 now = now_ms();
    for (int i = 0; i < kMaxPlayers; ++i) g_sess.last_peer_ms[i] = now;
}

void poll_game_packets() {
    uint8_t raw[kMaxPacketBytes];
    size_t actual = 0;
    u16 src_node = 0;
    while (R_SUCCEEDED(udsPullPacket(&g_sess.bind, raw, sizeof(raw), &actual, &src_node)) && actual > 0) {
        PacketKind kind{};
        if (!peek_packet_kind(raw, actual, kind)) continue;
        if (kind == PacketKind::Inputs) {
            InputsPacket pkt{};
            if (!decode_inputs(raw, actual, pkt)) continue;
            if (pkt.port < g_sess.player_count && pkt.port != g_sess.local_port) {
                g_sess.last_peer_ms[pkt.port] = now_ms();
                g_sess.engine.on_remote_inputs(pkt);
                if (g_sess.hosting) {
                    send_packet(UDS_BROADCAST_NETWORKNODEID, raw, actual);
                }
            }
        } else if (kind == PacketKind::Leave) {
            LeavePacket pkt{};
            if (!decode_leave(raw, actual, pkt)) continue;
            if (pkt.port < g_sess.player_count && pkt.port != g_sess.local_port) {
                g_sess.engine.mark_peer_left(pkt.port);
                if (g_sess.hosting) {
                    send_packet(UDS_BROADCAST_NETWORKNODEID, raw, actual);
                }
            }
        } else if (kind == PacketKind::StateSync) {
            StateSyncPacket sp{};
            if (!decode_state_sync(raw, actual, sp)) continue;
            if (!g_sess.hosting) {
                g_sess.pending_state = sp;
                g_sess.has_pending_state = true;
            }
        }
    }
}

} // namespace

extern "C" {

int eog_netplay_lobby_state(void) { return static_cast<int>(g_sess.mode); }

void eog_netplay_lobby_cycle(void) {
    if (g_sess.mode == LobbyMode::Off) start_host();
    else if (g_sess.mode == LobbyMode::Hosting) start_join();
    else close_session();
}

void eog_netplay_lobby_leave(void) {
    if (g_sess.mode != LobbyMode::Off) {
        if (g_sess.match_active) eog_netplay_shutdown();
        else close_session();
    }
}

const char* eog_netplay_lobby_title(void) { return "WIRELESS MULTIPLAYER"; }
const char* eog_netplay_lobby_label(void) { return "Wireless"; }
const char* eog_netplay_lobby_value_text(void) { return g_sess.value_text; }
const char* eog_netplay_lobby_note(void) { return g_sess.note_text; }

int eog_netplay_lobby_tick(int* io_player_count, int* io_stage, int* io_scenario, int* io_game_length, int* io_weapon_set, uint32_t* out_rng_seed) {
    if (g_sess.mode == LobbyMode::Off) return 0;

    const u64 now = now_ms();

    if (g_sess.mode == LobbyMode::Hosting) {
        if (io_stage) g_sess.last_stage = (uint8_t)*io_stage;
        if (io_scenario) g_sess.last_scenario = (uint8_t)*io_scenario;
        if (io_game_length) g_sess.last_game_length = (uint8_t)*io_game_length;
        if (io_weapon_set) g_sess.last_weapon_set = (uint8_t)*io_weapon_set;

        uint8_t raw[kMaxPacketBytes];
        size_t actual = 0;
        u16 src_node = 0;
        while (R_SUCCEEDED(udsPullPacket(&g_sess.bind, raw, sizeof(raw), &actual, &src_node)) && actual > 0) {
            PacketKind kind{};
            if (!peek_packet_kind(raw, actual, kind)) continue;
            if (kind == PacketKind::Hello) {
                HelloPacket hello{};
                if (!decode_hello(raw, actual, hello)) continue;
                int assigned = -1;
                for (int p = 1; p < kMaxPlayers; ++p) {
                    if (g_sess.port_client_id[p] == hello.client_id) {
                        assigned = p;
                        break;
                    }
                }
                if (assigned < 0 && hello.rom_hash == g_sess.rom_hash) {
                    for (int p = 1; p < kMaxPlayers; ++p) {
                        if (!(g_sess.occupied_mask & (1u << p))) {
                            assigned = p;
                            g_sess.occupied_mask |= (uint8_t)(1u << p);
                            g_sess.port_client_id[p] = hello.client_id;
                            g_sess.port_node_id[p] = src_node;
                            std::snprintf(g_sess.names[p], kMaxNameLen, "%s",
                                          hello.name[0] ? hello.name : "Player");
                            g_sess.player_count = 1;
                            for (int q = 1; q < kMaxPlayers; ++q) {
                                if (g_sess.occupied_mask & (1u << q)) g_sess.player_count = q + 1;
                            }
                            break;
                        }
                    }
                }
                WelcomePacket wp{};
                wp.client_id = hello.client_id;
                wp.assigned_port = (uint8_t)(assigned >= 0 ? assigned : 0);
                wp.player_count = (uint8_t)g_sess.player_count;
                wp.input_delay = (uint8_t)g_sess.input_delay;
                wp.accepted = (assigned >= 0 && hello.rom_hash == g_sess.rom_hash) ? 1 : 0;
                uint8_t out[kMaxPacketBytes];
                const size_t n = encode_welcome(wp, out, sizeof(out));
                send_packet(src_node, out, n);
                broadcast_lobby_state(0);
            }
        }
        if (now - g_sess.last_bcast_ms >= 200) {
            broadcast_lobby_state(0);
            g_sess.last_bcast_ms = now;
        }
        if (g_sess.player_count >= 2 && io_player_count) {
            *io_player_count = g_sess.player_count;
        }
        std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "Host (%d/4)", g_sess.player_count);
        if (g_sess.player_count >= 2) {
            std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "%d players connected. P1 press Start match!", g_sess.player_count);
        } else {
            std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "Hosting room. Waiting for P2-P4 to join.");
        }
        return 0;
    }

    if (g_sess.mode == LobbyMode::Scanning) {
        if (now - g_sess.last_scan_ms >= 500) {
            g_sess.last_scan_ms = now;
            size_t total = 0;
            udsNetworkScanInfo* networks = nullptr;
            const Result rc = udsScanBeacons(g_sess.scan_buf, 0x4000, &networks, &total,
                                             kWlanCommId, kWlanId8, nullptr, false);
            if (R_SUCCEEDED(rc) && total > 0 && networks) {
                udsNetworkStruct found_net = networks[0].network;
                std::free(g_sess.scan_buf);
                g_sess.scan_buf = nullptr;
                const Result crc = udsConnectNetwork(&found_net, kPassphrase, sizeof(kPassphrase),
                                                     &g_sess.bind, UDS_BROADCAST_NETWORKNODEID,
                                                     UDSCONTYPE_Client, kDataChannel, UDS_DEFAULT_RECVBUFSIZE);
                if (R_FAILED(crc)) {
                    close_session();
                    std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "Error");
                    std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "Join failed (0x%08lx).", (unsigned long)crc);
                    return 0;
                }
                g_sess.mode = LobbyMode::Joined;
                g_sess.hosting = false;
                g_sess.connected = true;
                g_sess.bound = true;
                g_sess.welcomed = false;
                g_sess.last_hello_ms = 0;
                g_sess.my_client_id = (uint32_t)(svcGetSystemTick() & 0xFFFFFFFFu) | 0x100u;
                std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "Joining...");
                std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "Connecting to P1 host...");
            }
        }
        return 0;
    }

    if (g_sess.mode == LobbyMode::Joined) {
        if (!g_sess.welcomed && now - g_sess.last_hello_ms >= 200) {
            HelloPacket hp{};
            hp.rom_hash = g_sess.rom_hash;
            hp.client_id = g_sess.my_client_id;
            std::snprintf(hp.name, kMaxNameLen, "%s", g_sess.local_name);
            uint8_t out[kMaxPacketBytes];
            const size_t n = encode_hello(hp, out, sizeof(out));
            send_packet(UDS_HOST_NETWORKNODEID, out, n);
            g_sess.last_hello_ms = now;
        }

        uint8_t raw[kMaxPacketBytes];
        size_t actual = 0;
        u16 src_node = 0;
        while (R_SUCCEEDED(udsPullPacket(&g_sess.bind, raw, sizeof(raw), &actual, &src_node)) && actual > 0) {
            PacketKind kind{};
            if (!peek_packet_kind(raw, actual, kind)) continue;
            if (kind == PacketKind::Welcome) {
                WelcomePacket wp{};
                if (!decode_welcome(raw, actual, wp) || wp.client_id != g_sess.my_client_id) continue;
                if (!wp.accepted) {
                    close_session("Host rejected join (build mismatch or full).");
                    return 0;
                }
                g_sess.local_port = wp.assigned_port;
                g_sess.player_count = wp.player_count;
                g_sess.input_delay = wp.input_delay;
                g_sess.welcomed = true;
                std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "P%d (%d/4)", g_sess.local_port + 1, g_sess.player_count);
                std::snprintf(g_sess.note_text, sizeof(g_sess.note_text), "Joined as P%d. Waiting for P1 to start...", g_sess.local_port + 1);
            } else if (kind == PacketKind::LobbyState) {
                LobbyStatePacket lp{};
                if (!decode_lobby_state(raw, actual, lp)) continue;
                g_sess.player_count = lp.player_count;
                g_sess.input_delay = lp.input_delay;
                g_sess.occupied_mask = lp.occupied_mask;
                if (io_player_count && g_sess.player_count >= 2) *io_player_count = g_sess.player_count;
                if (io_stage) *io_stage = lp.stage;
                if (io_scenario) *io_scenario = lp.scenario;
                if (io_game_length) *io_game_length = lp.game_length;
                if (g_sess.welcomed) {
                    std::snprintf(g_sess.value_text, sizeof(g_sess.value_text), "P%d (%d/4)", g_sess.local_port + 1, g_sess.player_count);
                }
            } else if (kind == PacketKind::StartMatch) {
                StartMatchPacket sp{};
                if (!decode_start_match(raw, actual, sp)) continue;
                if (sp.rng_seed != 0 && sp.rng_seed == g_sess.last_started_seed) continue;
                g_sess.last_started_seed = sp.rng_seed;
                g_sess.player_count = sp.player_count;
                g_sess.input_delay = sp.input_delay;
                g_sess.occupied_mask = sp.occupied_mask;
                g_sess.rng_seed = sp.rng_seed;
                if (io_player_count) *io_player_count = sp.player_count;
                if (io_stage) *io_stage = sp.stage;
                if (io_scenario) *io_scenario = sp.scenario;
                if (io_game_length) *io_game_length = sp.game_length;
                if (io_weapon_set) *io_weapon_set = (int)sp.weapon_set;
                if (out_rng_seed) *out_rng_seed = sp.rng_seed;
                begin_lockstep_match();
                return 1;
            }
        }
    }
    return 0;
}

void eog_netplay_host_start_match(int player_count, int stage, int scenario, int game_length, int weapon_set) {
    if (g_sess.mode != LobbyMode::Hosting || g_sess.match_active) return;
    g_sess.player_count = player_count < 2 ? (g_sess.player_count >= 2 ? g_sess.player_count : 2) : player_count;
    StartMatchPacket spkt{};
    spkt.player_count = (uint8_t)g_sess.player_count;
    spkt.input_delay = (uint8_t)g_sess.input_delay;
    spkt.occupied_mask = g_sess.occupied_mask;
    spkt.stage = (uint8_t)stage;
    spkt.scenario = (uint8_t)scenario;
    spkt.game_length = (uint8_t)game_length;
    spkt.weapon_set = (uint16_t)weapon_set;
    spkt.rng_seed = (uint32_t)(svcGetSystemTick() & 0xFFFFFFFFu) | 1u;
    g_sess.rng_seed = spkt.rng_seed;

    uint8_t raw[kMaxPacketBytes];
    const size_t n = encode_start_match(spkt, raw, sizeof(raw));
    for (int r = 0; r < 6; ++r) {
        send_packet(UDS_BROADCAST_NETWORKNODEID, raw, n);
        gspWaitForVBlank();
    }
    begin_lockstep_match();
}

void eog_netplay_match_end(void) {
    if (!g_sess.match_active) return;
    if (g_sess.bound) {
        LeavePacket lp{};
        lp.port = (uint8_t)g_sess.local_port;
        lp.reason = 1;
        uint8_t raw[kMaxPacketBytes];
        const size_t n = encode_leave(lp, raw, sizeof(raw));
        send_packet(g_sess.hosting ? UDS_BROADCAST_NETWORKNODEID : UDS_HOST_NETWORKNODEID, raw, n);
        size_t actual = 0;
        u16 src_node = 0;
        while (R_SUCCEEDED(udsPullPacket(&g_sess.bind, raw, sizeof(raw), &actual, &src_node)) && actual > 0) {}
    }
    g_sess.match_active = false;
    g_sess.engine.stop();
}

void eog_netplay_stage_begin(void) {
    if (!g_sess.match_active) return;
    if (g_sess.bound) {
        uint8_t raw[kMaxPacketBytes];
        size_t actual = 0;
        u16 src_node = 0;
        while (R_SUCCEEDED(udsPullPacket(&g_sess.bind, raw, sizeof(raw), &actual, &src_node)) && actual > 0) {}
    }
    begin_lockstep_match();
}

int eog_netplay_is_active(void) { return g_sess.match_active ? 1 : 0; }
int eog_netplay_player_count(void) { return g_sess.match_active ? g_sess.player_count : 1; }
int eog_netplay_local_port(void) { return g_sess.match_active ? g_sess.local_port : 0; }
int eog_netplay_own_view(void) { return g_sess.match_active ? 1 : 0; }
uint32_t eog_netplay_rng_seed(void) { return g_sess.rng_seed; }
uint32_t eog_netplay_current_read(void) { return g_sess.match_active ? g_sess.engine.current_read() : 0; }
uint8_t eog_netplay_active_mask(void) { return g_sess.match_active ? g_sess.engine.active_mask() : 0xFFu; }

void eog_netplay_sync_frame(
    uint16_t local_button, int8_t stick_x, int8_t stick_y,
    int8_t move_x, int8_t move_y, int8_t touch_dx, int8_t touch_dy,
    uint8_t actions) {
    if (!g_sess.match_active || !g_sess.engine.active()) return;

    Pad local_pad{};
    local_pad.button = local_button;
    local_pad.stick_x = stick_x;
    local_pad.stick_y = stick_y;
    local_pad.move_x = move_x;
    local_pad.move_y = move_y;
    local_pad.touch_dx = touch_dx;
    local_pad.touch_dy = touch_dy;
    local_pad.actions = actions;

    const InputsPacket out_pkt = g_sess.engine.push_local_input(local_pad);
    uint8_t raw[kMaxPacketBytes];
    const size_t raw_len = encode_inputs(out_pkt, raw, sizeof(raw));
    const u16 dst = g_sess.hosting ? UDS_BROADCAST_NETWORKNODEID : UDS_HOST_NETWORKNODEID;
    send_packet(dst, raw, raw_len);

    const u64 wait_start = now_ms();
    u64 last_resend = wait_start;

    while (!g_sess.engine.ready_to_advance()) {
        if (!aptMainLoop() || ((hidKeysHeld() & (KEY_SELECT | KEY_START)) == (KEY_SELECT | KEY_START))) {
            eog_netplay_shutdown();
            return;
        }
        poll_game_packets();
        if (g_sess.engine.ready_to_advance()) break;

        const u64 now = now_ms();
        if (now - last_resend >= kResendIntervalMs) {
            const InputsPacket retry = g_sess.engine.build_local_packet();
            const size_t rlen = encode_inputs(retry, raw, sizeof(raw));
            send_packet(dst, raw, rlen);
            last_resend = now;
        }
        if (now - wait_start >= kPeerTimeoutMs) {
            const uint8_t missing = g_sess.engine.missing_mask();
            for (int p = 0; p < g_sess.player_count; ++p) {
                if (missing & (1u << p)) {
                    g_sess.engine.mark_peer_left(p);
                }
            }
            break;
        }
        svcSleepThread(500 * 1000ll);
    }

    if (!g_sess.hosting && !(g_sess.engine.active_mask() & 1u)) {
        close_session("Host disconnected.");
        return;
    }

    g_sess.engine.pop_frame(g_sess.synced_pads);
}

uint16_t eog_netplay_get_pad(int port, int8_t* stick_x, int8_t* stick_y) {
    if (port < 0 || port >= kMaxPlayers) {
        if (stick_x) *stick_x = 0;
        if (stick_y) *stick_y = 0;
        return 0;
    }
    if (stick_x) *stick_x = g_sess.synced_pads[port].stick_x;
    if (stick_y) *stick_y = g_sess.synced_pads[port].stick_y;
    return g_sess.synced_pads[port].button;
}

void eog_netplay_get_motion(int port, int* move_x, int* move_y, int* touch_dx, int* touch_dy, unsigned* actions) {
    if (port < 0 || port >= kMaxPlayers) {
        if (move_x) *move_x = 0;
        if (move_y) *move_y = 0;
        if (touch_dx) *touch_dx = 0;
        if (touch_dy) *touch_dy = 0;
        if (actions) *actions = 0;
        return;
    }
    const Pad& p = g_sess.synced_pads[port];
    if (move_x) *move_x = p.move_x;
    if (move_y) *move_y = p.move_y;
    if (touch_dx) *touch_dx = p.touch_dx;
    if (touch_dy) *touch_dy = p.touch_dy;
    if (actions) {
        *actions = (unsigned)(p.actions & ~g_sess.prev_actions[port]);
        g_sess.prev_actions[port] = p.actions;
    }
}

void eog_netplay_send_state(int count, const struct EogPlayerStateSync* players) {
    if (!g_sess.match_active || !g_sess.hosting || !players || count <= 0) return;
    const uint32_t rd = g_sess.engine.current_read();
    if (rd == g_sess.last_state_sent_read || (rd % 3u) != 0) return;
    g_sess.last_state_sent_read = rd;
    StateSyncPacket pkt{};
    pkt.read = rd;
    pkt.player_count = (uint8_t)(count > kMaxPlayers ? kMaxPlayers : count);
    for (int i = 0; i < (int)pkt.player_count; ++i) {
        PlayerStateSync& d = pkt.players[i];
        d.x = players[i].x;
        d.y = players[i].y;
        d.z = players[i].z;
        int yd = (int)(players[i].yaw_deg * 10.0f);
        if (yd < -32768) yd = -32768;
        if (yd > 32767) yd = 32767;
        d.yaw_deg10 = (int16_t)yd;
        d.health_pct = (uint8_t)(players[i].health_pct < 0 ? 0 : (players[i].health_pct > 255 ? 255 : players[i].health_pct));
        d.dead = (uint8_t)(players[i].dead ? 1 : 0);
        d.weapon_right = (uint8_t)(players[i].weapon_right < 0 ? 0 : (players[i].weapon_right > 255 ? 255 : players[i].weapon_right));
        for (int k = 0; k < kMaxPlayers; ++k) {
            int kv = players[i].kills[k];
            d.kills[k] = (uint8_t)(kv < 0 ? 0 : (kv > 255 ? 255 : kv));
        }
    }
    uint8_t raw[kMaxPacketBytes];
    const size_t n = encode_state_sync(pkt, raw, sizeof(raw));
    send_packet(UDS_BROADCAST_NETWORKNODEID, raw, n);
}

int eog_netplay_take_state(int max_count, struct EogPlayerStateSync* out_players) {
    if (!g_sess.match_active || g_sess.hosting || !g_sess.has_pending_state || !out_players) return 0;
    g_sess.has_pending_state = false;
    const int n = (int)g_sess.pending_state.player_count < max_count ? (int)g_sess.pending_state.player_count : max_count;
    for (int i = 0; i < n; ++i) {
        const PlayerStateSync& s = g_sess.pending_state.players[i];
        out_players[i].x = s.x;
        out_players[i].y = s.y;
        out_players[i].z = s.z;
        out_players[i].yaw_deg = (float)s.yaw_deg10 * 0.1f;
        out_players[i].health_pct = s.health_pct;
        out_players[i].dead = s.dead;
        out_players[i].weapon_right = s.weapon_right;
        for (int k = 0; k < kMaxPlayers; ++k) out_players[i].kills[k] = s.kills[k];
    }
    return n;
}

void eog_netplay_shutdown(void) {
    if (g_sess.match_active && g_sess.bound) {
        LeavePacket lp{};
        lp.port = (uint8_t)g_sess.local_port;
        lp.reason = 0;
        uint8_t raw[kMaxPacketBytes];
        const size_t n = encode_leave(lp, raw, sizeof(raw));
        send_packet(g_sess.hosting ? UDS_BROADCAST_NETWORKNODEID : UDS_HOST_NETWORKNODEID, raw, n);
    }
    close_session();
}

} // extern "C"
