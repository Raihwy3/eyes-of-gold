#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace eog_netplay {

constexpr uint16_t kProtocolVersion = 1;
constexpr int kMaxPlayers = 4;
constexpr int kInputWindow = 8;
constexpr int kDefaultInputDelay = 3;
constexpr size_t kMaxPacketBytes = 160;
constexpr size_t kMaxNameLen = 12;

enum class PacketKind : uint8_t {
    Hello = 1,
    Welcome = 2,
    LobbyState = 3,
    StartMatch = 4,
    Inputs = 5,
    Leave = 6,
    StateSync = 7,
};

struct Pad {
    uint16_t button = 0;
    int8_t stick_x = 0;
    int8_t stick_y = 0;
    int8_t move_x = 0;
    int8_t move_y = 0;
    int8_t touch_dx = 0;
    int8_t touch_dy = 0;
    uint8_t actions = 0;
    uint8_t err_no = 0;

    bool operator==(const Pad& o) const {
        return button == o.button && stick_x == o.stick_x &&
               stick_y == o.stick_y && move_x == o.move_x &&
               move_y == o.move_y && touch_dx == o.touch_dx &&
               touch_dy == o.touch_dy && actions == o.actions &&
               err_no == o.err_no;
    }
};

struct HelloPacket {
    uint64_t rom_hash = 0;
    uint32_t client_id = 0;
    char name[kMaxNameLen]{};
};

struct WelcomePacket {
    uint32_t client_id = 0;
    uint8_t assigned_port = 0;
    uint8_t player_count = 1;
    uint8_t input_delay = kDefaultInputDelay;
    uint8_t accepted = 1;
};

struct LobbyStatePacket {
    uint8_t player_count = 1;
    uint8_t input_delay = kDefaultInputDelay;
    uint8_t occupied_mask = 1;
    uint8_t started = 0;
    uint8_t stage = 0;
    uint8_t scenario = 0;
    uint8_t game_length = 0;
    uint8_t weapon_set = 0;
    uint32_t client_ids[kMaxPlayers]{};
    char names[kMaxPlayers][kMaxNameLen]{};
};

struct StartMatchPacket {
    uint8_t player_count = 2;
    uint8_t input_delay = kDefaultInputDelay;
    uint8_t occupied_mask = 3;
    uint8_t stage = 0;
    uint8_t scenario = 0;
    uint8_t game_length = 0;
    uint16_t weapon_set = 0;
    uint32_t rng_seed = 0;
};

struct InputsPacket {
    uint8_t port = 0;
    uint8_t count = 0; // 1..kInputWindow
    uint32_t first_read = 0;
    Pad pads[kInputWindow]{};
};

struct LeavePacket {
    uint8_t port = 0;
    uint8_t reason = 0;
};

struct PlayerStateSync {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    int16_t yaw_deg10 = 0;
    uint8_t health_pct = 100;
    uint8_t dead = 0;
    uint8_t weapon_right = 0;
    uint8_t kills[kMaxPlayers]{};
};

struct StateSyncPacket {
    uint32_t read = 0;
    uint8_t player_count = 0;
    PlayerStateSync players[kMaxPlayers]{};
};

namespace detail {
inline void put_u8(uint8_t*& p, uint8_t v) { *p++ = v; }
inline void put_u16(uint8_t*& p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p += 2;
}
inline void put_u32(uint8_t*& p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
    p += 4;
}
inline void put_u64(uint8_t*& p, uint64_t v) {
    for (int i = 0; i < 8; ++i) p[i] = (uint8_t)((v >> (i * 8)) & 0xFFu);
    p += 8;
}
inline uint8_t get_u8(const uint8_t*& p) { return *p++; }
inline uint16_t get_u16(const uint8_t*& p) {
    const uint16_t v = (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
    p += 2;
    return v;
}
inline uint32_t get_u32(const uint8_t*& p) {
    const uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    p += 4;
    return v;
}
inline uint64_t get_u64(const uint8_t*& p) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= (uint64_t)p[i] << (i * 8);
    p += 8;
    return v;
}
inline void write_header(uint8_t*& p, PacketKind kind) {
    put_u8(p, 'E');
    put_u8(p, 'G');
    put_u16(p, kProtocolVersion);
    put_u8(p, static_cast<uint8_t>(kind));
}
inline bool read_header(const uint8_t*& p, size_t len, PacketKind& kind) {
    if (len < 5) return false;
    if (p[0] != 'E' || p[1] != 'G') return false;
    p += 2;
    if (get_u16(p) != kProtocolVersion) return false;
    kind = static_cast<PacketKind>(get_u8(p));
    return true;
}
} // namespace detail

inline size_t encode_hello(const HelloPacket& pkt, uint8_t* out, size_t cap) {
    if (cap < 5 + 12 + kMaxNameLen) return 0;
    uint8_t* p = out;
    detail::write_header(p, PacketKind::Hello);
    detail::put_u64(p, pkt.rom_hash);
    detail::put_u32(p, pkt.client_id);
    std::memcpy(p, pkt.name, kMaxNameLen);
    p += kMaxNameLen;
    return (size_t)(p - out);
}

inline bool decode_hello(const uint8_t* data, size_t len, HelloPacket& out) {
    const uint8_t* p = data;
    PacketKind kind{};
    if (!detail::read_header(p, len, kind) || kind != PacketKind::Hello) return false;
    if (len != 5 + 12 + kMaxNameLen) return false;
    out.rom_hash = detail::get_u64(p);
    out.client_id = detail::get_u32(p);
    std::memcpy(out.name, p, kMaxNameLen);
    out.name[kMaxNameLen - 1] = '\0';
    return true;
}

inline size_t encode_welcome(const WelcomePacket& pkt, uint8_t* out, size_t cap) {
    if (cap < 5 + 8) return 0;
    uint8_t* p = out;
    detail::write_header(p, PacketKind::Welcome);
    detail::put_u32(p, pkt.client_id);
    detail::put_u8(p, pkt.assigned_port);
    detail::put_u8(p, pkt.player_count);
    detail::put_u8(p, pkt.input_delay);
    detail::put_u8(p, pkt.accepted);
    return (size_t)(p - out);
}

inline bool decode_welcome(const uint8_t* data, size_t len, WelcomePacket& out) {
    const uint8_t* p = data;
    PacketKind kind{};
    if (!detail::read_header(p, len, kind) || kind != PacketKind::Welcome) return false;
    if (len != 5 + 8) return false;
    out.client_id = detail::get_u32(p);
    out.assigned_port = detail::get_u8(p);
    out.player_count = detail::get_u8(p);
    out.input_delay = detail::get_u8(p);
    out.accepted = detail::get_u8(p);
    return out.assigned_port < kMaxPlayers && out.player_count >= 1 && out.player_count <= kMaxPlayers;
}

inline size_t encode_lobby_state(const LobbyStatePacket& pkt, uint8_t* out, size_t cap) {
    const size_t need = 5 + 8 + kMaxPlayers * 4 + kMaxPlayers * kMaxNameLen;
    if (cap < need) return 0;
    uint8_t* p = out;
    detail::write_header(p, PacketKind::LobbyState);
    detail::put_u8(p, pkt.player_count);
    detail::put_u8(p, pkt.input_delay);
    detail::put_u8(p, pkt.occupied_mask);
    detail::put_u8(p, pkt.started);
    detail::put_u8(p, pkt.stage);
    detail::put_u8(p, pkt.scenario);
    detail::put_u8(p, pkt.game_length);
    detail::put_u8(p, pkt.weapon_set);
    for (int i = 0; i < kMaxPlayers; ++i) {
        detail::put_u32(p, pkt.client_ids[i]);
    }
    for (int i = 0; i < kMaxPlayers; ++i) {
        std::memcpy(p, pkt.names[i], kMaxNameLen);
        p += kMaxNameLen;
    }
    return (size_t)(p - out);
}

inline bool decode_lobby_state(const uint8_t* data, size_t len, LobbyStatePacket& out) {
    const size_t need = 5 + 8 + kMaxPlayers * 4 + kMaxPlayers * kMaxNameLen;
    const uint8_t* p = data;
    PacketKind kind{};
    if (!detail::read_header(p, len, kind) || kind != PacketKind::LobbyState) return false;
    if (len != need) return false;
    out.player_count = detail::get_u8(p);
    out.input_delay = detail::get_u8(p);
    out.occupied_mask = detail::get_u8(p);
    out.started = detail::get_u8(p);
    out.stage = detail::get_u8(p);
    out.scenario = detail::get_u8(p);
    out.game_length = detail::get_u8(p);
    out.weapon_set = detail::get_u8(p);
    for (int i = 0; i < kMaxPlayers; ++i) {
        out.client_ids[i] = detail::get_u32(p);
    }
    for (int i = 0; i < kMaxPlayers; ++i) {
        std::memcpy(out.names[i], p, kMaxNameLen);
        out.names[i][kMaxNameLen - 1] = '\0';
        p += kMaxNameLen;
    }
    return out.player_count >= 1 && out.player_count <= kMaxPlayers;
}

inline size_t encode_start_match(const StartMatchPacket& pkt, uint8_t* out, size_t cap) {
    if (cap < 5 + 12) return 0;
    uint8_t* p = out;
    detail::write_header(p, PacketKind::StartMatch);
    detail::put_u8(p, pkt.player_count);
    detail::put_u8(p, pkt.input_delay);
    detail::put_u8(p, pkt.occupied_mask);
    detail::put_u8(p, pkt.stage);
    detail::put_u8(p, pkt.scenario);
    detail::put_u8(p, pkt.game_length);
    detail::put_u16(p, pkt.weapon_set);
    detail::put_u32(p, pkt.rng_seed);
    return (size_t)(p - out);
}

inline bool decode_start_match(const uint8_t* data, size_t len, StartMatchPacket& out) {
    const uint8_t* p = data;
    PacketKind kind{};
    if (!detail::read_header(p, len, kind) || kind != PacketKind::StartMatch) return false;
    if (len != 5 + 12) return false;
    out.player_count = detail::get_u8(p);
    out.input_delay = detail::get_u8(p);
    out.occupied_mask = detail::get_u8(p);
    out.stage = detail::get_u8(p);
    out.scenario = detail::get_u8(p);
    out.game_length = detail::get_u8(p);
    out.weapon_set = detail::get_u16(p);
    out.rng_seed = detail::get_u32(p);
    return out.player_count >= 2 && out.player_count <= kMaxPlayers && out.input_delay <= 8;
}

inline size_t encode_inputs(const InputsPacket& pkt, uint8_t* out, size_t cap) {
    if (pkt.port >= kMaxPlayers || pkt.count == 0 || pkt.count > kInputWindow) return 0;
    const size_t need = 5 + 6 + (size_t)pkt.count * 10;
    if (cap < need) return 0;
    uint8_t* p = out;
    detail::write_header(p, PacketKind::Inputs);
    detail::put_u8(p, pkt.port);
    detail::put_u8(p, pkt.count);
    detail::put_u32(p, pkt.first_read);
    for (uint8_t i = 0; i < pkt.count; ++i) {
        detail::put_u16(p, pkt.pads[i].button);
        detail::put_u8(p, (uint8_t)pkt.pads[i].stick_x);
        detail::put_u8(p, (uint8_t)pkt.pads[i].stick_y);
        detail::put_u8(p, (uint8_t)pkt.pads[i].move_x);
        detail::put_u8(p, (uint8_t)pkt.pads[i].move_y);
        detail::put_u8(p, (uint8_t)pkt.pads[i].touch_dx);
        detail::put_u8(p, (uint8_t)pkt.pads[i].touch_dy);
        detail::put_u8(p, pkt.pads[i].actions);
        detail::put_u8(p, pkt.pads[i].err_no);
    }
    return (size_t)(p - out);
}

inline bool decode_inputs(const uint8_t* data, size_t len, InputsPacket& out) {
    const uint8_t* p = data;
    PacketKind kind{};
    if (!detail::read_header(p, len, kind) || kind != PacketKind::Inputs) return false;
    if (len < 5 + 6) return false;
    out.port = detail::get_u8(p);
    out.count = detail::get_u8(p);
    out.first_read = detail::get_u32(p);
    if (out.port >= kMaxPlayers || out.count == 0 || out.count > kInputWindow) return false;
    if (len != 5 + 6 + (size_t)out.count * 10) return false;
    for (uint8_t i = 0; i < out.count; ++i) {
        out.pads[i].button = detail::get_u16(p);
        out.pads[i].stick_x = (int8_t)detail::get_u8(p);
        out.pads[i].stick_y = (int8_t)detail::get_u8(p);
        out.pads[i].move_x = (int8_t)detail::get_u8(p);
        out.pads[i].move_y = (int8_t)detail::get_u8(p);
        out.pads[i].touch_dx = (int8_t)detail::get_u8(p);
        out.pads[i].touch_dy = (int8_t)detail::get_u8(p);
        out.pads[i].actions = detail::get_u8(p);
        out.pads[i].err_no = detail::get_u8(p);
    }
    return true;
}

inline size_t encode_leave(const LeavePacket& pkt, uint8_t* out, size_t cap) {
    if (cap < 5 + 2) return 0;
    uint8_t* p = out;
    detail::write_header(p, PacketKind::Leave);
    detail::put_u8(p, pkt.port);
    detail::put_u8(p, pkt.reason);
    return (size_t)(p - out);
}

inline bool decode_leave(const uint8_t* data, size_t len, LeavePacket& out) {
    const uint8_t* p = data;
    PacketKind kind{};
    if (!detail::read_header(p, len, kind) || kind != PacketKind::Leave) return false;
    if (len != 5 + 2) return false;
    out.port = detail::get_u8(p);
    out.reason = detail::get_u8(p);
    return out.port < kMaxPlayers;
}

inline bool peek_packet_kind(const uint8_t* data, size_t len, PacketKind& kind) {
    const uint8_t* p = data;
    return detail::read_header(p, len, kind);
}

inline size_t encode_state_sync(const StateSyncPacket& pkt, uint8_t* out, size_t cap) {
    if (pkt.player_count == 0 || pkt.player_count > kMaxPlayers) return 0;
    const size_t need = 5 + 5 + (size_t)pkt.player_count * 21;
    if (cap < need) return 0;
    uint8_t* p = out;
    detail::write_header(p, PacketKind::StateSync);
    detail::put_u32(p, pkt.read);
    detail::put_u8(p, pkt.player_count);
    for (uint8_t i = 0; i < pkt.player_count; ++i) {
        const PlayerStateSync& s = pkt.players[i];
        uint32_t bx = 0, by = 0, bz = 0;
        std::memcpy(&bx, &s.x, 4);
        std::memcpy(&by, &s.y, 4);
        std::memcpy(&bz, &s.z, 4);
        detail::put_u32(p, bx);
        detail::put_u32(p, by);
        detail::put_u32(p, bz);
        detail::put_u16(p, (uint16_t)s.yaw_deg10);
        detail::put_u8(p, s.health_pct);
        detail::put_u8(p, s.dead);
        detail::put_u8(p, s.weapon_right);
        for (int k = 0; k < kMaxPlayers; ++k) detail::put_u8(p, s.kills[k]);
    }
    return (size_t)(p - out);
}

inline bool decode_state_sync(const uint8_t* data, size_t len, StateSyncPacket& out) {
    const uint8_t* p = data;
    PacketKind kind{};
    if (!detail::read_header(p, len, kind) || kind != PacketKind::StateSync) return false;
    if (len < 5 + 5) return false;
    out.read = detail::get_u32(p);
    out.player_count = detail::get_u8(p);
    if (out.player_count == 0 || out.player_count > kMaxPlayers) return false;
    if (len != 5 + 5 + (size_t)out.player_count * 21) return false;
    for (uint8_t i = 0; i < out.player_count; ++i) {
        PlayerStateSync& s = out.players[i];
        uint32_t bx = detail::get_u32(p);
        uint32_t by = detail::get_u32(p);
        uint32_t bz = detail::get_u32(p);
        std::memcpy(&s.x, &bx, 4);
        std::memcpy(&s.y, &by, 4);
        std::memcpy(&s.z, &bz, 4);
        s.yaw_deg10 = (int16_t)detail::get_u16(p);
        s.health_pct = detail::get_u8(p);
        s.dead = detail::get_u8(p);
        s.weapon_right = detail::get_u8(p);
        for (int k = 0; k < kMaxPlayers; ++k) s.kills[k] = detail::get_u8(p);
    }
    return true;
}

} // namespace eog_netplay
