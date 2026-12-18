// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "session_client.h"
#include "unicode_escape.h"
#include "TextService.h"

namespace wnn::learning {
// UI スレッドだけで使う。通常の終了・外部終了・破棄で旧入力を無効にする。
struct CompositionState {
    Ime::TextService* owner;
    Ime::ComPtr<IUnknown> context;
    bool active = true;
};
class CompositionOwner {
public:
    ~CompositionOwner() { invalidate(); }
    CompositionOwner() = default;
    CompositionOwner(const CompositionOwner&) = delete;
    CompositionOwner& operator=(const CompositionOwner&) = delete;
    void begin(Ime::TextService& owner, ITfContext* context) {
        invalidate();
        auto identity = Ime::ComPtr<IUnknown>::queryFrom(context);
        if (identity) state_ = std::make_shared<CompositionState>(CompositionState{&owner, std::move(identity), true});
    }
    void invalidate() { if (state_) state_->active = false; state_.reset(); }
    std::shared_ptr<const CompositionState> current() const { return state_; }
private:
    std::shared_ptr<CompositionState> state_;
};
enum class Reason { accept, new_reading, ascii, toggle };
struct Result {
    HRESULT status = E_FAIL;
    bool tsf_confirmed = false, attempted = false, updated = false, saved = false, outcome_unknown = false;
    bool partial_update = false, partial_save = false;
    std::optional<wnn_policy_report> detail;
};
class Completion {
public:
    std::optional<Result> take() {
        std::lock_guard<std::mutex> lock(mutex_);
        auto result = result_; result_.reset(); return result;
    }
private:
    friend class Ticket;
    void publish(Result result) { std::lock_guard<std::mutex> lock(mutex_); result_ = result; }
    std::mutex mutex_;
    std::optional<Result> result_;
};
class Ticket {
public:
    // 画面が採用した応答そのものと、同じ接続の現在の候補を照合する。
    static std::unique_ptr<Ticket> prepare(std::unique_ptr<session::Client>& client,
        const std::shared_ptr<const session::Snapshot>& displayed, const std::vector<uint32_t>& selected,
        const std::wstring& text, Reason reason, const std::shared_ptr<const CompositionState>& composition, DWORD timeout = 8000) {
        if (!composition || !composition->active || !client || !displayed || client->current_snapshot() != displayed || !timeout
            || static_cast<unsigned>(reason) > static_cast<unsigned>(Reason::toggle)
            || selected.size() != displayed->segments.size() || selected.empty() || selected.size() > 64) return {};
        std::wstring expected;
        auto choices = session::numbers({static_cast<uint32_t>(selected.size())});
        for (size_t i = 0; i < selected.size(); ++i) {
            const auto& candidates = displayed->segments[i].candidates;
            if (selected[i] >= candidates.size()) return {};
            expected += unicode_escape::decode(candidates[selected[i]].text);
            if (expected.size() > 4096) return {};
            session::number(choices, selected[i]);
        }
        if (text.empty() || text != expected) return {};
        auto ticket = std::unique_ptr<Ticket>(new Ticket(displayed, std::move(choices), text, composition, timeout));
        // これ以降の UI 後始末が接続を破棄しても、この確定対象は保持される。
        ticket->client_ = std::move(client);
        return ticket;
    }
    ~Ticket() { if (!used_) completion_->publish(Result{E_ABORT}); }
    Ticket(const Ticket&) = delete;
    Ticket& operator=(const Ticket&) = delete;
    std::shared_ptr<Completion> completion() const { return completion_; }
    HRESULT commit(Ime::TextService& service, Ime::EditSession* edit) {
        if (used_) return E_UNEXPECTED;
        used_ = true;
        auto context = edit && edit->context() ? Ime::ComPtr<IUnknown>::queryFrom(static_cast<ITfContext*>(edit->context())) : Ime::ComPtr<IUnknown>{};
        if (!composition_->active || composition_->owner != &service || !context
            || static_cast<IUnknown*>(context) != static_cast<IUnknown*>(composition_->context)
            || !client_ || client_->current_snapshot() != snapshot_) {
            reclaimable_ = true; completion_->publish(Result{E_ABORT}); return E_ABORT;
        }
        const HRESULT hr = service.commitCompositionChecked(edit, text_.c_str(), static_cast<int>(text_.size()));
        if (hr != S_OK) { reclaimable_ = true; completion_->publish(Result{hr}); return hr; }
        // S_OK の後で初めて学習要求を渡す。スレッドには Service / COM を渡さない。
        auto completion = completion_;
        const auto generation = snapshot_->generation;
        const auto timeout = timeout_;
        try {
            std::thread([client = std::move(client_), payload = std::move(choices_), completion, generation, timeout]() mutable {
                Result result; result.tsf_confirmed = true;
                try {
                    if (client->policy_learning()) policy_notify(*client, generation, std::move(payload), timeout, result);
                    else if (!client->submit(session::commit, generation, std::move(payload), timeout)) result.status = E_ABORT;
                    else {
                        result.attempted = true;
                        auto update = await(*client, timeout);
                        result.status = update.ok() ? S_OK : FAILED(update.status) ? update.status : HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
                        result.outcome_unknown = update.outcome_unknown;
                        result.updated = update.ok();
                        if (result.updated) {
                            if (!client->submit(session::save, generation, {}, timeout)) result.status = E_ABORT;
                            else {
                                auto saved = await(*client, timeout);
                                result.status = saved.ok() ? S_OK : FAILED(saved.status) ? saved.status : HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
                                result.saved = saved.ok(); result.outcome_unknown = saved.outcome_unknown;
                            }
                        }
                    }
                } catch (...) {
                    result.status = E_OUTOFMEMORY;
                    result.outcome_unknown = result.attempted && !result.saved;
                }
                client.reset(); completion->publish(result);
            }).detach();
        } catch (...) { completion_->publish(Result{E_OUTOFMEMORY, true}); }
        // 学習側の失敗で確定済み本文を失敗扱いに戻さない。
        return S_OK;
    }
    // TSF 失敗後、未確定状態を再利用する場合だけ呼出元へ返せる。
    std::unique_ptr<session::Client> reclaim() { if (!reclaimable_) return nullptr; reclaimable_ = false; return std::move(client_); }
private:
    Ticket(std::shared_ptr<const session::Snapshot> snapshot, session::Bytes choices,
           std::wstring text, std::shared_ptr<const CompositionState> composition, DWORD timeout) : snapshot_(std::move(snapshot)), choices_(std::move(choices)),
           text_(std::move(text)), composition_(std::move(composition)), timeout_(timeout), completion_(std::make_shared<Completion>()) {}
    static void policy_notify(session::Client& client, uint32_t generation, session::Bytes payload, DWORD timeout, Result& result) {
        if (!client.submit(session::policy_commit, generation, std::move(payload), timeout)) { result.status = E_ABORT; return; }
        result.attempted = true;
        auto update = await(client, timeout);
        result.status = FAILED(update.status) ? update.status : HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
        result.outcome_unknown = update.outcome_unknown;
        if (!update.ok() || !update.detail) return;
        result.detail = update.detail;
        const auto original = *update.detail;
        result.updated = original.update_complete != 0;
        result.partial_update = !result.updated && original.updated > 0;
        if (result.outcome_unknown || (!result.updated && !original.attempted)) return;
        // 一部更新が既知の場合も、その保存を試みる。更新の失敗記録は残す。
        if (!client.submit(session::policy_save, generation, {}, timeout)) { result.status = E_ABORT; return; }
        auto saved = await(client, timeout);
        result.status = FAILED(saved.status) ? saved.status : HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
        result.outcome_unknown = saved.outcome_unknown;
        if (!saved.ok() || !saved.detail) return;
        if (!session::same_update(original, *saved.detail)) {
            const uint32_t saved_header[]={session::magic,session::version,static_cast<uint32_t>(saved.payload.size()),saved.id,saved.operation,saved.generation,saved.code};
            session::record_validation_fault(4,client.process_id(),saved.operation,saved.id,generation,saved_header,saved.payload.data(),saved.payload.size());
            const uint32_t update_header[]={session::magic,session::version,static_cast<uint32_t>(update.payload.size()),update.id,update.operation,update.generation,update.code};
            session::record_validation_fault(5,client.process_id(),update.operation,update.id,generation,update_header,update.payload.data(),update.payload.size());
            result.status = HRESULT_FROM_WIN32(ERROR_INVALID_DATA); result.outcome_unknown = true; return;
        }
        result.detail = saved.detail;
        const auto& d = *saved.detail;
        result.saved = !d.save_error && !d.save_failed && !d.save_unknown && d.saved == d.save_attempted;
        result.partial_save = !result.saved && d.saved > 0;
        if (result.updated && result.saved && !result.outcome_unknown) result.status = S_OK;
    }
    static session::Reply await(session::Client& client, DWORD timeout) {
        const auto deadline = GetTickCount64() + timeout + 1000;
        for (;;) {
            if (auto reply = client.take()) return std::move(*reply);
            if (client.closed() || GetTickCount64() >= deadline) {
                client.stop(); session::Reply failure;
                failure.status = HRESULT_FROM_WIN32(ERROR_TIMEOUT); failure.outcome_unknown = true; return failure;
            }
            Sleep(2);
        }
    }
    std::unique_ptr<session::Client> client_;
    std::shared_ptr<const session::Snapshot> snapshot_;
    session::Bytes choices_;
    std::wstring text_;
    std::shared_ptr<const CompositionState> composition_;
    DWORD timeout_;
    bool used_ = false, reclaimable_ = false;
    std::shared_ptr<Completion> completion_;
};
}
