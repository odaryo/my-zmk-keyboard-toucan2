/*
 * Copyright (c) 2026 The ZMK Contributors
 *
 * SPDX-License-Identifier: MIT
 *
 * Touch-resume-layer input processor.
 *
 * 一部のチェーンにしか入れないことは避ける。レイヤ override が一致するとベースの
 * チェーンは走らないので、入っていないチェーンで触れたり離したりすると接触状態が
 * 実際とずれる。
 */

#define DT_DRV_COMPAT zmk_input_processor_touch_resume_layer

#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/input/input.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>

#include <drivers/input_processor.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

struct trl_config {
    uint8_t released_layer;
    uint8_t activate_layer;
};

struct trl_data {
    /* 入力スレッドが書き、レイヤを変えたスレッド(通常はシステムワークキュー)が読む */
    atomic_t touching;
};

static int trl_handle_event(const struct device *dev, struct input_event *event, uint32_t param1,
                            uint32_t param2, struct zmk_input_processor_state *state) {
    struct trl_data *data = dev->data;

    /* 指を離したことの記録を、レイヤを抜くプロセッサより後にしないこと。間に
     * released_layer の解放が割り込むと、抜いた直後にレイヤを入れ直して残る。
     * 先に記録すれば、割り込みが記録の前なら後続が抜き、後ならそもそも入れない。 */
    if (event->type == INPUT_EV_KEY && event->code == INPUT_BTN_TOUCH) {
        atomic_set(&data->touching, event->value != 0);
    }

    return ZMK_INPUT_PROC_CONTINUE;
}

static struct zmk_input_processor_driver_api trl_driver_api = {
    .handle_event = trl_handle_event,
};

#define TRL_INST(n)                                                                                \
    static const struct trl_config trl_config_##n = {                                              \
        .released_layer = DT_INST_PROP(n, released_layer),                                         \
        .activate_layer = DT_INST_PROP(n, activate_layer),                                         \
    };                                                                                             \
    static struct trl_data trl_data_##n = {};                                                      \
    DEVICE_DT_INST_DEFINE(n, NULL, NULL, &trl_data_##n, &trl_config_##n, POST_KERNEL,              \
                          CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &trl_driver_api);

DT_INST_FOREACH_STATUS_OKAY(TRL_INST)

/* peripheral で外さないと、keymap.c とレイヤのイベントが無くリンクできない */
#if DT_HAS_COMPAT_STATUS_OKAY(DT_DRV_COMPAT) &&                                                    \
    (!IS_ENABLED(CONFIG_ZMK_SPLIT) || IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))

#include <zmk/event_manager.h>
#include <zmk/events/layer_state_changed.h>
#include <zmk/keymap.h>

static void trl_layer_released(const struct device *dev, uint8_t layer) {
    const struct trl_config *cfg = dev->config;
    struct trl_data *data = dev->data;

    if (layer != cfg->released_layer || !atomic_get(&data->touching)) {
        return;
    }

    LOG_DBG("touch resume: layer %d released while touching -> layer %d", layer,
            cfg->activate_layer);
    zmk_keymap_layer_activate(cfg->activate_layer);
}

#define TRL_LAYER_RELEASED(n) trl_layer_released(DEVICE_DT_INST_GET(n), ev->layer);

static int trl_layer_state_listener(const zmk_event_t *eh) {
    const struct zmk_layer_state_changed *ev = as_zmk_layer_state_changed(eh);

    if (ev != NULL && !ev->state) {
        DT_INST_FOREACH_STATUS_OKAY(TRL_LAYER_RELEASED)
    }

    return ZMK_EV_EVENT_BUBBLE;
}

ZMK_LISTENER(input_processor_touch_resume_layer, trl_layer_state_listener);
ZMK_SUBSCRIPTION(input_processor_touch_resume_layer, zmk_layer_state_changed);

#endif
