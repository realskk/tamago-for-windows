// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
namespace wnn::line { enum class Command { home, end, kill, word_forward, word_backward }; inline bool word(Command command){return command==Command::word_forward||command==Command::word_backward;} }
