#pragma once
#include "contour/qr_camera_win.hpp"
#include <memory>
#include <optional>
namespace contour {
enum class QrHostPhase{starting,listing,capturing,stopping,completed,empty,unavailable,failed,cancelled};
struct QrHostSnapshot{QrHostPhase phase=QrHostPhase::starting;bool finished=false,cleanup_confirmed=false,forced=false,awaiting_completion=false;std::uint32_t owned_pid=0;std::uint64_t owned_birth=0;bool process_exit_confirmed=false,job_query_ok=false;std::uint32_t job_active=0,job_error=0,failure_stage=0;};
// Detached bounded supervisor owns only its exact private job and state. No UI HWND,
// callback or user path is captured. Destruction requests cancellation, never blocks.
class QrHostSession{
public:
    struct State;
    QrHostSession()=default;
    QrHostSession(QrHostSession&&)noexcept;
    QrHostSession& operator=(QrHostSession&&)noexcept;
    QrHostSession(const QrHostSession&)=delete;QrHostSession& operator=(const QrHostSession&)=delete;
    ~QrHostSession();
    static QrHostSession enumerate();
    static QrHostSession scan(const std::wstring& exact_device);
    QrHostSnapshot snapshot()const;
    void cancel()noexcept;
    std::optional<QrCameraFrame> take_preview();
    std::vector<QrCameraDevice> take_devices();
    QrScanResult take_result();
private:
    explicit QrHostSession(std::shared_ptr<State> state):state_(std::move(state)){}
    std::shared_ptr<State> state_;
    friend struct QrHostLauncher;
};
}
