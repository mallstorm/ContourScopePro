#pragma once
#include <cstdint>
#include <optional>
#include <vector>
namespace contour {
enum class RatingOutcome { success, failure, inconclusive };
struct RatingObservation {
    RatingOutcome outcome=RatingOutcome::inconclusive;
    std::uint64_t at_ms=0;
    long long latency_ms=-1;
    bool https=false;
};
struct ServerRating {
    std::uint64_t checks=0,successes=0,failure_streak=0;
    std::optional<std::uint64_t> checked_at,success_at,alive_since;
    std::vector<long long> recent;
    bool https=false,last_success=false;
    void record(RatingObservation observation);
    long long median()const;
    int score(std::uint64_t now_ms)const;
    bool eligible(std::uint64_t now_ms,std::uint64_t freshness_ms)const;
};
// Monotonic active-session clock, original Android weights and 15-minute/+15 hysteresis.
// A missing result means no presently verified preferred exit, never a direct fallback.
class ScoreSelection {
    std::optional<std::size_t> current_;
    std::uint64_t last_evaluation_=0;
public:
    std::optional<std::size_t> choose(const std::vector<ServerRating>& ratings,std::uint64_t now_ms,std::uint64_t freshness_ms=180000);
    void clear()noexcept{current_.reset();last_evaluation_=0;}
};
}

