// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "model.h"
namespace wnn {
// Service と試験で同じ状態遷移を使い、取消と一覧を閉じる操作を区別する。
template<class StopBackend>
std::wstring apply_composition_action(Model& model, Action action, StopBackend stop_backend) {
    if (action == Action::begin || ((action == Action::cancel || action == Action::accept) && !model.popup)
        || action == Action::ascii || action == Action::wide_ascii
        || action == Action::backspace || action == Action::erase || (action == Action::kill_end && !model.popup)) stop_backend();
    return model.apply(action);
}
}
