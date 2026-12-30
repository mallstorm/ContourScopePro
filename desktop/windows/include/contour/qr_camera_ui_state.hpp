#pragma once
#include <cstdint>
#include <limits>
#include <optional>
namespace contour {
// UI-thread-only authority for one explicit local camera operation. The detached
// supervisor has its own cancellation; this gate invalidates any queued UI data.
class QrUiCaptureGate {
    std::uint64_t epoch_=0,active_=0;bool blocked_=false;
    void advance()noexcept{if(epoch_==(std::numeric_limits<std::uint64_t>::max)())blocked_=true;else ++epoch_;}
public:
    std::optional<std::uint64_t> begin(bool visible)noexcept{if(!visible||active_||blocked_)return {};advance();if(blocked_)return {};active_=epoch_;return active_;}
    bool accepts(std::uint64_t ticket,bool visible)const noexcept{return visible&&!blocked_&&ticket&&active_==ticket&&epoch_==ticket;}
    void cancel()noexcept{if(active_&&active_==epoch_)advance();}
    bool finish(std::uint64_t ticket,bool visible,bool cleanup_confirmed)noexcept{
        if(!ticket||active_!=ticket)return false;const bool publish=cleanup_confirmed&&accepts(ticket,visible);active_=0;if(!cleanup_confirmed)blocked_=true;return publish;
    }
    bool pending()const noexcept{return active_!=0;}
    bool blocked()const noexcept{return blocked_;}
};
}
