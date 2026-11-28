#ifndef EOG_NETPLAY_UDS_3DS_H
#define EOG_NETPLAY_UDS_3DS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* In-menu Wireless Room (nwm::UDS) state:
 * 0 = Off, 1 = Hosting (P1), 2 = Scanning for room, 3 = Joined (P2-P4). */
int eog_netplay_lobby_state(void);
void eog_netplay_lobby_cycle(void);
void eog_netplay_lobby_leave(void);
const char *eog_netplay_lobby_title(void);
const char *eog_netplay_lobby_label(void);
const char *eog_netplay_lobby_value_text(void);
const char *eog_netplay_lobby_note(void);

/* Polls UDS in MENU_MP_OPTIONS.
 * Host: accepts joining peers and broadcasts stage/scenario/game_length/player_count.
 * Client: receives LobbyState (updating *io_*), and returns 1 when P1 starts the match. */
int eog_netplay_lobby_tick(int *io_player_count, int *io_stage, int *io_scenario, int *io_game_length, int *io_weapon_set, uint32_t *out_rng_seed);

/* Called by P1 when starting the multiplayer match from MENU_MP_OPTIONS. */
void eog_netplay_host_start_match(int player_count, int stage, int scenario, int game_length, int weapon_set);

/* Called when returning from MENU_RUN_STAGE back to the menus. */
void eog_netplay_match_end(void);
void eog_netplay_stage_begin(void);

int eog_netplay_is_active(void);
int eog_netplay_player_count(void);
int eog_netplay_local_port(void);
int eog_netplay_own_view(void);
uint32_t eog_netplay_rng_seed(void);
uint32_t eog_netplay_current_read(void);
uint8_t eog_netplay_active_mask(void);

/* Exchanges local hardware inputs with peers over UDS and stores synced pads
 * for ports 0..player_count-1. Called once per osContStartReadData(). */
void eog_netplay_sync_frame(
    uint16_t local_button, int8_t stick_x, int8_t stick_y,
    int8_t move_x, int8_t move_y, int8_t touch_dx, int8_t touch_dy,
    uint8_t actions);

uint16_t eog_netplay_get_pad(int port, int8_t *stick_x, int8_t *stick_y);
void eog_netplay_get_motion(int port, int *move_x, int *move_y, int *touch_dx, int *touch_dy, unsigned *actions);

struct EogPlayerStateSync {
    float x, y, z, yaw_deg;
    int health_pct, dead, weapon_right;
    int kills[4];
};
void eog_netplay_send_state(int count, const struct EogPlayerStateSync *players);
int eog_netplay_take_state(int max_count, struct EogPlayerStateSync *out_players);

void eog_netplay_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
