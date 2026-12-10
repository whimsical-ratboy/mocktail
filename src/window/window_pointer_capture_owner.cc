#include "window/window_pointer_capture_owner.h"

#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>

#include <cstdio>

namespace mocktail {
namespace window {

namespace {

// ClearQuery may be called by teardown reached from the native query itself.
// Such a call owns the in-flight marker and must not wait for its own stack to
// unwind.
thread_local WindowPointerCaptureOwner* t_pointer_query_owner = nullptr;

}  // namespace

WindowPointerCaptureOwner::WindowPointerCaptureOwner(
    PointerCaptureBackend* backend)
    : backend_(backend) {}

WindowPointerCaptureOwner::~WindowPointerCaptureOwner() { Shutdown(); }

bool WindowPointerCaptureOwner::RegisterQuery(MouseLockQueryCallback callback,
                                              void* context) {
  if (callback == nullptr || context == nullptr) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  if (clearing_ || callback_ != nullptr) {
    return false;
  }
  callback_ = callback;
  context_ = context;
  return true;
}

void WindowPointerCaptureOwner::ClearQuery() {
  std::unique_lock<std::mutex> lock(mutex_);
  condition_.wait(lock, [this] { return !clearing_; });
  clearing_ = true;
  callback_ = nullptr;
  context_ = nullptr;
  condition_.wait(lock, [this] {
    return in_flight_ == 0 || t_pointer_query_owner == this;
  });
  clearing_ = false;
  lock.unlock();
  condition_.notify_all();
}

bool WindowPointerCaptureOwner::Pump(bool text_input_active) {
  if (!focused_) {
    return Apply(false, true, true);
  }
  MouseLockQueryCallback callback = nullptr;
  void* context = nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!clearing_ && callback_ != nullptr) {
      callback = callback_;
      context = context_;
      ++in_flight_;
    }
  }

  bool locked_center = false;
  const bool query_ok =
      callback != nullptr &&
      [&] {
        WindowPointerCaptureOwner* previous_query_owner =
            t_pointer_query_owner;
        t_pointer_query_owner = this;
        struct ResetCallbackMarker {
          WindowPointerCaptureOwner* previous_query_owner;
          ~ResetCallbackMarker() {
            t_pointer_query_owner = previous_query_owner;
          }
        } reset_callback_marker{previous_query_owner};
        return callback(context, &locked_center);
      }();
  if (callback != nullptr) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      --in_flight_;
    }
    condition_.notify_all();
  }
  const bool native_lock_active = query_ok && locked_center;
  native_lock_observed_ = native_lock_active;

  if (wait_for_native_unlock_after_right_drag_ && !native_lock_active) {
    wait_for_native_unlock_after_right_drag_ = false;
  }
  const bool client_active = query_ok;
  const bool native_capture_active = client_active && native_lock_active;
  const bool right_drag_active = right_button_held_;

  const bool capture_requested =
      native_capture_active || (right_drag_active && !text_input_active);
  const bool cursor_visible = !client_active && !capture_requested;

  // FIX: If native lock was active at ANY point during capture, or is active now,
  // NEVER warp the cursor back on release. Only pure RMB drags should restore the anchor.
  const bool had_native_lock = native_lock_active_ || native_capture_active ||
                               native_lock_was_active_before_right_drag_ ||
                               shift_key_pressed_during_right_drag_;

  const bool restore_anchor_on_release =
      right_drag_active && !had_native_lock;

  // Remember native lock state for the next pump evaluation
  native_lock_active_ = native_capture_active;

  return Apply(capture_requested, cursor_visible, restore_anchor_on_release);
}

bool WindowPointerCaptureOwner::OnRightButton(bool pressed,
                                              bool text_input_active) {
  if (pressed) {
    focused_ = true;
    // Snapshot whether native lock already predates this drag so the
    // drag's eventual release is never mistaken for a pure transient one.
    native_lock_was_active_before_right_drag_ = native_lock_observed_;
    shift_key_pressed_during_right_drag_ = false;
  }
  right_button_held_ = pressed;
  return Pump(text_input_active);
}

bool WindowPointerCaptureOwner::OnShiftKeyPressed(bool text_input_active) {
  focused_ = true;
  const bool result = Pump(text_input_active);
  // If Shift just turned on native lock while a drag was still active, the
  // RMB release that follows must preserve the lock's grab, not restore
  // the drag's now-irrelevant anchor.
  if (right_button_held_ && native_lock_observed_) {
    shift_key_pressed_during_right_drag_ = true;
  }
  return result;
}

bool WindowPointerCaptureOwner::NeedsRightButtonReleaseRecovery(
    bool /*observed_pressed*/) const {
  return false;
}

bool WindowPointerCaptureOwner::ShouldDispatchMouseMotion() {
  if (discard_next_motion_after_right_drag_) {
    discard_next_motion_after_right_drag_ = false;
    return false;
  }
  return true;
}

bool WindowPointerCaptureOwner::OnFocusGained(bool text_input_active) {
  focused_ = true;
  return Pump(text_input_active);
}

bool WindowPointerCaptureOwner::OnFocusLost() {
  focused_ = false;
  right_button_held_ = false;
  native_lock_observed_ = false;
  native_lock_active_ = false; // <-- ADD THIS
  native_lock_was_active_before_right_drag_ = false;
  shift_key_pressed_during_right_drag_ = false;
  wait_for_native_unlock_after_right_drag_ = false;
  discard_next_motion_after_right_drag_ = false;
  return Apply(false, true, true);
}

bool WindowPointerCaptureOwner::Shutdown() {
  ClearQuery();
  focused_ = false;
  right_button_held_ = false;
  native_lock_observed_ = false;
  native_lock_active_ = false; // <-- ADD THIS
  native_lock_was_active_before_right_drag_ = false;
  shift_key_pressed_during_right_drag_ = false;
  wait_for_native_unlock_after_right_drag_ = false;
  discard_next_motion_after_right_drag_ = false;
  if (backend_ == nullptr) {
    captured_ = false;
    cursor_visible_ = true;
    return true;
  }
  const bool was_captured = captured_;
  const bool cursor_was_hidden = !cursor_visible_;
  const bool result = backend_->Shutdown();
  captured_ = false;
  cursor_visible_ = true;
  if (was_captured) {
    std::fprintf(stderr,
                 "  [input] SDL relative pointer capture released for shutdown\n");
  }
  if (cursor_was_hidden) {
    std::fprintf(stderr, "  [input] SDL system cursor shown for shutdown\n");
  }
  return result;
}

bool WindowPointerCaptureOwner::Apply(bool capture, bool cursor_visible,
                                      bool restore_anchor_on_release) {
  if (capture == captured_ && cursor_visible == cursor_visible_) {
    return true;
  }
  if (backend_ == nullptr) {
    captured_ = false;
    cursor_visible_ = true;
    return !capture && cursor_visible;
  }
  const bool releasing_capture = captured_ && !capture;
  if (backend_->Apply(capture, cursor_visible, restore_anchor_on_release)) {
    const bool capture_changed = capture != captured_;
    const bool cursor_changed = cursor_visible != cursor_visible_;
    captured_ = capture;
    cursor_visible_ = cursor_visible;
    if (capture_changed && capture) {
      std::fprintf(stderr, "  [input] SDL relative pointer capture enabled\n");
    } else if (capture_changed) {
      std::fprintf(stderr, "  [input] SDL relative pointer capture released\n");
    }
    if (cursor_changed) {
      std::fprintf(stderr, "  [input] SDL system cursor %s\n",
                   cursor_visible ? "shown" : "hidden");
    }
    if (releasing_capture) {
      // Warping the cursor (to anchor or center) synthesizes a relative motion
      // event on display servers (Wayland/X11). Swallow the next motion delta.
      discard_next_motion_after_right_drag_ = true;
    }
    return true;
  }
  backend_->Apply(false, true, false);
  captured_ = false;
  cursor_visible_ = true;
  return false;
}

bool SdlPointerCaptureBackend::Apply(bool relative_mode, bool cursor_visible,
                                     bool restore_anchor_on_release) {
  auto* window = static_cast<SDL_Window*>(window_);
  if (window == nullptr) {
    return false;
  }

  if (relative_mode && !relative_mode_) {
    SDL_GetMouseState(&capture_anchor_x_, &capture_anchor_y_);
    capture_anchor_valid_ = true;
    SDL_SetWindowMouseGrab(window, true);
  }
  if (!relative_mode && relative_mode_) {
    if (restore_anchor_on_release && capture_anchor_valid_) {
      // Transient right-drag release: restore pointer to where the drag started.
      SDL_WarpMouseInWindow(window, capture_anchor_x_, capture_anchor_y_);
    } else {
      // Shift Lock / native lock release: warp system pointer to the center of
      // the window so the compositor cursor aligns with the in-game crosshair.
      int w = 0;
      int h = 0;
      SDL_GetWindowSize(window, &w, &h);
      if (w > 0 && h > 0) {
        SDL_WarpMouseInWindow(window, static_cast<float>(w) / 2.0f,
                              static_cast<float>(h) / 2.0f);
      }
    }
    SDL_SetWindowMouseGrab(window, false);
  }
  if (relative_mode != relative_mode_ &&
      !SDL_SetWindowRelativeMouseMode(window, relative_mode)) {
    if (relative_mode) {
      capture_anchor_valid_ = false;
      SDL_SetWindowMouseGrab(window, false);
    }
    return false;
  }
  relative_mode_ = relative_mode;
  if (!relative_mode_) {
    capture_anchor_valid_ = false;
  }
  return cursor_visible ? SDL_ShowCursor() : SDL_HideCursor();
}

bool SdlPointerCaptureBackend::Shutdown() {
  auto* window = static_cast<SDL_Window*>(window_);
  if (window == nullptr) {
    relative_mode_ = false;
    capture_anchor_valid_ = false;
    return false;
  }
  const bool relative_released =
      !relative_mode_ || SDL_SetWindowRelativeMouseMode(window, false);
  SDL_SetWindowMouseGrab(window, false);
  relative_mode_ = false;
  capture_anchor_valid_ = false;
  return SDL_ShowCursor() && relative_released;
}

}  // namespace window
}  // namespace mocktail
