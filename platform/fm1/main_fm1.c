/* MOONDUB FM-1 Main Entry Point (FM-1_707) */
#include "mdb_hal.h"
#include "mdb/engine.h"
#include "mdb/ui.h"
#include "mdb/storage.h"
#include <stdio.h>

extern void mdb_fm1_bsp_boot_init(void);
extern void mdb_fm1_start_irqs(void);
extern void mdb_fm1_show_audio_err(void);
extern void mdb_fm1_housekeeping(void);
extern void mdb_fm1_wait_tick(void);
extern bool mdb_fm1_midi_consume_panic(void);

static mdb_engine_t g_engine;
static mdb_ui_t     g_ui;

static void fm1_audio_cb(float *out_lr, uint32_t frames, void *user)
{
    mdb_engine_process((mdb_engine_t *)user, out_lr, frames);
}

static void update_leds(const mdb_ui_t *ui, const mdb_engine_t *eng)
{
    for (uint16_t b = 0u; b < MDB_BTN_COUNT; ++b) {
        mdb_hal_led_set_level(b, mdb_ui_btn_led(ui, eng, b));
    }
    for (uint16_t k = 0u; k < 27u; ++k) {
        mdb_hal_led_set_level((uint16_t)(14u + k), mdb_ui_key_led(ui, eng, k));
    }
}

int main(void)
{
    mdb_fm1_bsp_boot_init();

    uint32_t sr = mdb_hal_audio_sample_rate();
    mdb_engine_init(&g_engine, sr);

    mdb_storage_io_t sio = {
        .read       = mdb_hal_storage_read,
        .erase_slot = mdb_hal_storage_erase_slot,
        .write      = mdb_hal_storage_write,
        .slot_count = (uint32_t)mdb_hal_storage_slot_count()
    };
    if (mdb_storage_load(&sio, &g_engine.project, NULL)) {
        mdb_analyze_harmony(&g_engine.project, &g_engine.harmony);
        mdb_engine_sync_params(&g_engine);
    }

    mdb_ui_init(&g_ui, mdb_hal_display_framebuffer());
    mdb_ui_render(&g_ui, &g_engine);
    if (g_ui.gfx.dirty) {
        mdb_hal_display_flush_rect(g_ui.gfx.dx0, g_ui.gfx.dy0,
                                   (uint16_t)(g_ui.gfx.dx1 - g_ui.gfx.dx0),
                                   (uint16_t)(g_ui.gfx.dy1 - g_ui.gfx.dy0));
        mdb_gfx_clear_dirty(&g_ui.gfx);
    }

    /* Audio init MUST run with global IRQs disabled and BEFORE fm1_guard_lock_top() */
    bool audio_ok = mdb_hal_audio_start(fm1_audio_cb, sr, 256u, &g_engine);
    mdb_fm1_start_irqs();
    if (!audio_ok) {
        mdb_fm1_show_audio_err();
        g_ui.needs_full_redraw = true;
    }

    uint32_t saved_gen = g_engine.dirty_gen;
    uint32_t last_edit_us = mdb_hal_time_us();
    uint32_t last_us = last_edit_us;
    uint32_t last_led_us = last_us;
    uint32_t last_draw_us = last_us;

    for (;;) {
        mdb_fm1_housekeeping();

        if (mdb_fm1_midi_consume_panic()) {
            (void)mdb_engine_post_panic(&g_engine);
        }
        {
            uint8_t mbuf[32];
            size_t nu = mdb_hal_midi_recv(MDB_MIDI_USB, mbuf, sizeof(mbuf));
            for (size_t i = 0u; i < nu; ++i) (void)mdb_engine_post_midi_byte(&g_engine, mbuf[i]);
            size_t nt = mdb_hal_midi_recv(MDB_MIDI_TRS, mbuf, sizeof(mbuf));
            for (size_t i = 0u; i < nt; ++i) (void)mdb_engine_post_midi_byte(&g_engine, mbuf[i]);
            size_t tx = mdb_engine_pop_midi_tx(&g_engine, mbuf, sizeof(mbuf));
            for (size_t i = 0u; i < tx; ++i) (void)mdb_hal_midi_send(MDB_MIDI_USB, &mbuf[i], 1u);
        }

        uint32_t now_us = mdb_hal_time_us();
        uint32_t dt_ms = (now_us - last_us) / 1000u;
        if (dt_ms >= 20u) {
            last_us = now_us;
            mdb_ui_service(&g_ui, &g_engine, dt_ms);
        }

        mdb_input_event_t evt;
        for (unsigned budget = 0u; budget < 24u && mdb_hal_input_poll(&evt); ++budget) {
            if (evt.type == MDB_EVT_KEY_DOWN)      mdb_ui_on_key(&g_ui, &g_engine, evt.code, true);
            else if (evt.type == MDB_EVT_KEY_UP)   mdb_ui_on_key(&g_ui, &g_engine, evt.code, false);
            else if (evt.type == MDB_EVT_BTN_DOWN) mdb_ui_on_button(&g_ui, &g_engine, evt.code, true);
            else if (evt.type == MDB_EVT_BTN_UP)   mdb_ui_on_button(&g_ui, &g_engine, evt.code, false);
            else if (evt.type == MDB_EVT_ENC_DELTA) mdb_ui_on_encoder(&g_ui, &g_engine, evt.code, evt.value);
        }

        if (g_engine.dirty_gen != saved_gen) {
            last_edit_us = now_us;
        }
        /* Safe Flash commit: only when stopped (debounced 2s) or manual OCT- hold */
        if (g_ui.manual_save_req || (!g_engine.seq.playing && g_engine.dirty_gen != saved_gen && (now_us - last_edit_us >= 2000000u))) {
            mdb_storage_result_t res = mdb_storage_save_ex(&sio, &g_engine.project);
            g_ui.manual_save_req = false;
            if (res == MDB_STORE_OK) {
                saved_gen = g_engine.dirty_gen;
            }
            g_ui.needs_full_redraw = true;
        }

        if (now_us - last_led_us >= 50000u) {
            last_led_us = now_us;
            update_leds(&g_ui, &g_engine);
        }

        uint32_t draw_period = (g_ui.page == MDB_PAGE_SCREENSAVER) ? 125000u : 50000u;
        if (mdb_hal_cpu_load_pct() > 75u) draw_period = 125000u;
        if (now_us - last_draw_us < draw_period) {
            mdb_fm1_wait_tick();
            continue;
        }
        last_draw_us = now_us;
        mdb_ui_render(&g_ui, &g_engine);
        if (g_ui.gfx.dirty) {
            mdb_hal_display_flush_rect(g_ui.gfx.dx0, g_ui.gfx.dy0,
                                       (uint16_t)(g_ui.gfx.dx1 - g_ui.gfx.dx0),
                                       (uint16_t)(g_ui.gfx.dy1 - g_ui.gfx.dy0));
            mdb_gfx_clear_dirty(&g_ui.gfx);
        }
        mdb_fm1_wait_tick();
    }
    return 0;
}
