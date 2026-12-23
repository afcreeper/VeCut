#include "vecut/project.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <unordered_set>
#include <utility>

namespace vecut {
namespace {
std::string make_id(std::uint64_t value) {
    return "vc-" + std::to_string(value);
}
bool valid(MediaKind kind) {
    return kind == MediaKind::Video || kind == MediaKind::Audio || kind == MediaKind::Image;
}
bool valid(TrackKind kind) {
    return kind == TrackKind::Video || kind == TrackKind::Audio || kind == TrackKind::Overlay;
}
bool valid(TransitionKind kind) {
    return kind >= TransitionKind::None && kind <= TransitionKind::SlideRightToLeft;
}
bool valid(AnimationKind kind) {
    return kind >= AnimationKind::None && kind <= AnimationKind::RotateCounterClockwise;
}
bool valid(KeyframeProperty prop) {
    return prop >= KeyframeProperty::Opacity && prop <= KeyframeProperty::PanY;
}
bool valid(EasingKind easing) {
    return easing == EasingKind::Linear || easing == EasingKind::EaseInOut;
}
bool tracks_compatible(TrackKind track_kind, MediaKind media_kind) {
    return (track_kind == TrackKind::Audio && media_kind == MediaKind::Audio) ||
           (track_kind != TrackKind::Audio && media_kind != MediaKind::Audio);
}
bool add_would_overflow(std::int64_t a, std::int64_t b) {
    return b > 0 && a > std::numeric_limits<std::int64_t>::max() - b;
}
}

Project::Project(std::string name)
    : id_("project-1"), name_(name.empty() ? "Untitled Project" : std::move(name)) {}

const std::string& Project::id() const noexcept { return id_; }
const std::string& Project::name() const noexcept { return name_; }
void Project::set_name(std::string name) {
    name_ = name.empty() ? "Untitled Project" : std::move(name);
}
const std::vector<MediaAsset>& Project::media() const noexcept { return media_; }
const std::vector<Track>& Project::tracks() const noexcept { return tracks_; }

bool Project::add_media(MediaAsset asset) {
    if (asset.uri.empty() || asset.id.empty() || !valid(asset.kind) ||
        asset.duration_ms < 0 || asset.width < 0 || asset.height < 0) return false;
    const auto duplicate = std::find_if(media_.begin(), media_.end(),
        [&](const MediaAsset& item) { return item.id == asset.id; });
    if (duplicate != media_.end()) return false;
    media_.push_back(std::move(asset));
    return true;
}

bool Project::update_media_info(const std::string& media_id, std::int64_t duration_ms,
                                int width, int height) {
    if (duration_ms < 0 || width < 0 || height < 0) return false;
    const auto it = std::find_if(media_.begin(), media_.end(),
        [&](const MediaAsset& item) { return item.id == media_id; });
    if (it == media_.end()) return false;
    for (const auto& track : tracks_) {
        for (const auto& clip : track.clips) {
            if (clip.media_id == media_id && clip.source_out_ms > duration_ms)
                return false;
        }
    }
    it->duration_ms = duration_ms;
    it->width = width;
    it->height = height;
    return true;
}

bool Project::add_track(Track track) {
    if (!valid(track.kind) || !track.clips.empty()) return false;
    if (track.id.empty()) {
        do {
            track.id = make_id(next_id_++);
        } while (find_track(track.id));
    }
    if (find_track(track.id)) return false;
    tracks_.push_back(std::move(track));
    return true;
}

bool Project::rename_track(const std::string& track_id, std::string name) {
    Track* track = find_track(track_id);
    if (!track || name.empty()) return false;
    track->name = std::move(name);
    return true;
}

bool Project::set_track_muted(const std::string& track_id, bool muted) {
    Track* track = find_track(track_id);
    if (!track) return false;
    track->muted = muted;
    return true;
}

bool Project::set_track_visible(const std::string& track_id, bool visible) {
    Track* track = find_track(track_id);
    if (!track) return false;
    track->visible = visible;
    return true;
}

bool Project::set_track_solo(const std::string& track_id, bool solo) {
    Track* track = find_track(track_id);
    if (!track) return false;
    track->solo = solo;
    return true;
}

bool Project::move_track(const std::string& track_id, std::size_t target_index) {
    if (target_index >= tracks_.size()) return false;
    const auto it = std::find_if(tracks_.begin(), tracks_.end(),
        [&](const Track& track) { return track.id == track_id; });
    if (it == tracks_.end()) return false;
    const auto current_index = static_cast<std::size_t>(std::distance(tracks_.begin(), it));
    if (current_index == target_index) return true;
    Track moving = std::move(*it);
    tracks_.erase(it);
    const auto insertion_index = std::min(target_index, tracks_.size());
    tracks_.insert(tracks_.begin() + static_cast<std::ptrdiff_t>(insertion_index),
                   std::move(moving));
    return true;
}

bool Project::remove_track(const std::string& track_id) {
    const auto old_size = tracks_.size();
    tracks_.erase(std::remove_if(tracks_.begin(), tracks_.end(),
        [&](const Track& track) { return track.id == track_id; }), tracks_.end());
    return tracks_.size() != old_size;
}

bool Project::add_clip(const std::string& track_id, Clip clip) {
    Track* track = find_track(track_id);
    const MediaAsset* asset = find_media(clip.media_id);
    if (!track || !asset || clip.id.empty() || !valid(track->kind) ||
        !valid(asset->kind) || !valid(clip.incoming_transition.kind) ||
        !valid(clip.animation.kind)) return false;
    for (const auto& existing_track : tracks_) {
        if (std::any_of(existing_track.clips.begin(), existing_track.clips.end(),
            [&](const Clip& existing) { return existing.id == clip.id; })) return false;
    }
    if (clip.source_in_ms < 0 || clip.source_out_ms <= clip.source_in_ms ||
        clip.source_out_ms > asset->duration_ms) return false;
    if (!std::isfinite(clip.volume) || clip.volume < 0.0 || clip.volume > 4.0)
        return false;
    if (!tracks_compatible(track->kind, asset->kind)) return false;
    const auto clip_duration = clip.source_out_ms - clip.source_in_ms;
    if (clip.incoming_transition.kind == TransitionKind::None)
        clip.incoming_transition.duration_ms = 0;
    if (clip.animation.kind == AnimationKind::None)
        clip.animation.duration_ms = 0;
    if (clip.incoming_transition.duration_ms < 0 ||
        clip.incoming_transition.duration_ms > clip_duration) return false;
    if (clip.animation.duration_ms < 0 || clip.animation.duration_ms > clip_duration ||
        clip.incoming_transition.fade_in_ms < 0 ||
        clip.incoming_transition.fade_in_ms > clip_duration ||
        clip.incoming_transition.fade_out_ms < 0 ||
        clip.incoming_transition.fade_out_ms > clip_duration ||
        (track->kind == TrackKind::Audio &&
         (clip.animation.kind != AnimationKind::None || clip.animation.duration_ms != 0 ||
          clip.incoming_transition.fade_in_ms != 0 || clip.incoming_transition.fade_out_ms != 0 ||
          !clip.keyframes.empty()))) return false;
    for (const auto& kf : clip.keyframes) {
        if (!valid(kf.property) || !valid(kf.easing) || !std::isfinite(kf.value) ||
            kf.time_ms < 0 || kf.time_ms > clip_duration)
            return false;
    }
    if (clip.timeline_start_ms < -1) return false;
    if (clip.timeline_start_ms == -1) {
        std::int64_t track_end = 0;
        for (const auto& existing : track->clips) {
            const auto existing_duration = existing.source_out_ms - existing.source_in_ms;
            if (add_would_overflow(existing.timeline_start_ms, existing_duration)) return false;
            track_end = std::max(track_end, existing.timeline_start_ms + existing_duration);
        }
        clip.timeline_start_ms = track_end;
    }
    if (add_would_overflow(clip.timeline_start_ms, clip.source_out_ms - clip.source_in_ms))
        return false;
    track->clips.push_back(std::move(clip));
    return true;
}

bool Project::remove_clip(const std::string& track_id, const std::string& clip_id) {
    Track* track = find_track(track_id);
    if (!track) return false;
    const auto old_size = track->clips.size();
    track->clips.erase(std::remove_if(track->clips.begin(), track->clips.end(),
        [&](const Clip& clip) { return clip.id == clip_id; }), track->clips.end());
    return track->clips.size() != old_size;
}

bool Project::trim_clip(const std::string& track_id, const std::string& clip_id,
                        std::int64_t source_in_ms, std::int64_t source_out_ms) {
    Track* track = find_track(track_id);
    if (!track) return false;
    Clip* clip = find_clip(*track, clip_id);
    if (!clip) return false;
    const MediaAsset* asset = find_media(clip->media_id);
    if (!asset || source_in_ms < 0 || source_out_ms <= source_in_ms ||
        source_out_ms > asset->duration_ms) return false;
    const auto new_duration = source_out_ms - source_in_ms;
    if (clip->incoming_transition.duration_ms > new_duration ||
        clip->animation.duration_ms > new_duration ||
        clip->incoming_transition.fade_in_ms > new_duration ||
        clip->incoming_transition.fade_out_ms > new_duration) return false;
    clip->source_in_ms = source_in_ms;
    clip->source_out_ms = source_out_ms;
    for (auto& kf : clip->keyframes) {
        kf.time_ms = std::clamp<std::int64_t>(kf.time_ms, 0, new_duration);
    }
    return true;
}

bool Project::set_transition(const std::string& track_id, const std::string& clip_id,
                             Transition transition) {
    Track* track = find_track(track_id);
    if (!track || !valid(transition.kind) || transition.duration_ms < 0) return false;
    Clip* clip = find_clip(*track, clip_id);
    if (!clip) return false;
    const auto clip_duration = clip->source_out_ms - clip->source_in_ms;
    if (transition.kind == TransitionKind::None) transition.duration_ms = 0;
    if (transition.duration_ms > clip_duration || transition.fade_in_ms < 0 ||
        transition.fade_in_ms > clip_duration || transition.fade_out_ms < 0 ||
        transition.fade_out_ms > clip_duration ||
        (track->kind == TrackKind::Audio &&
         (transition.fade_in_ms != 0 || transition.fade_out_ms != 0))) return false;
    clip->incoming_transition = transition;
    return true;
}

bool Project::set_clip_animation(const std::string& track_id, const std::string& clip_id,
                                 ClipAnimation animation) {
    Track* track = find_track(track_id);
    if (!track || track->kind == TrackKind::Audio || !valid(animation.kind) ||
        animation.duration_ms < 0) return false;
    Clip* clip = find_clip(*track, clip_id);
    if (!clip || animation.duration_ms > clip->source_out_ms - clip->source_in_ms) return false;
    if (animation.kind == AnimationKind::None) animation.duration_ms = 0;
    clip->animation = animation;
    return true;
}

bool Project::set_clip_keyframes(const std::string& track_id, const std::string& clip_id,
                                 std::vector<Keyframe> keyframes) {
    Track* track = find_track(track_id);
    if (!track || track->kind == TrackKind::Audio) return false;
    Clip* clip = find_clip(*track, clip_id);
    if (!clip) return false;
    const auto clip_duration = clip->source_out_ms - clip->source_in_ms;
    for (const auto& kf : keyframes) {
        if (!valid(kf.property) || !valid(kf.easing) || !std::isfinite(kf.value) ||
            kf.time_ms < 0 || kf.time_ms > clip_duration)
            return false;
    }
    std::stable_sort(keyframes.begin(), keyframes.end(),
        [](const Keyframe& a, const Keyframe& b) {
            if (a.property != b.property) return a.property < b.property;
            return a.time_ms < b.time_ms;
        });
    clip->keyframes = std::move(keyframes);
    return true;
}

bool Project::set_clip_volume(const std::string& track_id, const std::string& clip_id,
                              double volume) {
    if (!std::isfinite(volume) || volume < 0.0 || volume > 4.0) return false;
    Track* track = find_track(track_id);
    if (!track) return false;
    Clip* clip = find_clip(*track, clip_id);
    if (!clip) return false;
    clip->volume = volume;
    return true;
}

std::optional<std::string> Project::split_clip(const std::string& track_id,
                                                const std::string& clip_id,
                                                std::int64_t split_source_time_ms) {
    Track* track = find_track(track_id);
    if (!track) return std::nullopt;
    const auto it = std::find_if(track->clips.begin(), track->clips.end(),
        [&](const Clip& clip) { return clip.id == clip_id; });
    if (it == track->clips.end() || split_source_time_ms <= it->source_in_ms ||
        split_source_time_ms >= it->source_out_ms) return std::nullopt;

    const auto split_offset = split_source_time_ms - it->source_in_ms;
    if (add_would_overflow(it->timeline_start_ms, split_offset)) return std::nullopt;
    const auto right_duration = it->source_out_ms - split_source_time_ms;

    Clip right = *it;
    do {
        right.id = make_id(next_id_++);
    } while (std::any_of(tracks_.begin(), tracks_.end(), [&](const Track& candidate) {
        return std::any_of(candidate.clips.begin(), candidate.clips.end(),
            [&](const Clip& existing) { return existing.id == right.id; });
    }));
    right.source_in_ms = split_source_time_ms;
    right.timeline_start_ms += split_offset;
    right.incoming_transition = {};
    right.animation.duration_ms = std::min(right.animation.duration_ms, right_duration);

    std::vector<Keyframe> left_keyframes;
    std::vector<Keyframe> right_keyframes;
    for (const auto& kf : it->keyframes) {
        if (kf.time_ms <= split_offset) {
            left_keyframes.push_back(kf);
        } else {
            Keyframe shifted = kf;
            shifted.time_ms -= split_offset;
            right_keyframes.push_back(shifted);
        }
    }
    right.keyframes = std::move(right_keyframes);

    it->source_out_ms = split_source_time_ms;
    it->incoming_transition.duration_ms = std::min(it->incoming_transition.duration_ms, split_offset);
    it->incoming_transition.fade_in_ms = std::min(it->incoming_transition.fade_in_ms, split_offset);
    it->incoming_transition.fade_out_ms = std::min(it->incoming_transition.fade_out_ms, split_offset);
    it->animation.duration_ms = std::min(it->animation.duration_ms, split_offset);
    it->keyframes = std::move(left_keyframes);

    const std::string new_id = right.id;
    track->clips.insert(std::next(it), std::move(right));
    return new_id;
}

bool Project::move_clip_to_time(const std::string& track_id, const std::string& clip_id,
                                std::int64_t timeline_start_ms) {
    Track* track = find_track(track_id);
    if (!track || timeline_start_ms < 0) return false;
    Clip* clip = find_clip(*track, clip_id);
    if (!clip || add_would_overflow(timeline_start_ms,
        clip->source_out_ms - clip->source_in_ms)) return false;
    clip->timeline_start_ms = timeline_start_ms;
    return true;
}

bool Project::move_clip_to_track(const std::string& from_track_id, const std::string& clip_id,
                                 const std::string& to_track_id, std::int64_t timeline_start_ms) {
    if (timeline_start_ms < 0) return false;
    if (from_track_id == to_track_id)
        return move_clip_to_time(from_track_id, clip_id, timeline_start_ms);

    Track* from_track = find_track(from_track_id);
    Track* to_track = find_track(to_track_id);
    if (!from_track || !to_track) return false;

    const auto it = std::find_if(from_track->clips.begin(), from_track->clips.end(),
        [&](const Clip& clip) { return clip.id == clip_id; });
    if (it == from_track->clips.end()) return false;

    const MediaAsset* asset = find_media(it->media_id);
    if (!asset || !tracks_compatible(to_track->kind, asset->kind)) return false;
    if (add_would_overflow(timeline_start_ms, it->source_out_ms - it->source_in_ms))
        return false;

    Clip moving = std::move(*it);
    from_track->clips.erase(it);
    moving.timeline_start_ms = timeline_start_ms;
    to_track->clips.push_back(std::move(moving));
    return true;
}

bool Project::move_clip(const std::string& track_id, const std::string& clip_id,
                        std::size_t target_index) {
    Track* track = find_track(track_id);
    if (!track || target_index >= track->clips.size()) return false;
    const auto it = std::find_if(track->clips.begin(), track->clips.end(),
        [&](const Clip& clip) { return clip.id == clip_id; });
    if (it == track->clips.end()) return false;

    const auto current_index = static_cast<std::size_t>(std::distance(track->clips.begin(), it));
    if (current_index == target_index) return true;

    Clip moving = std::move(*it);
    track->clips.erase(it);
    // target_index is the desired final index in the original ordering. If the
    // clip was last, erasing it makes the new end equal to target_index.
    const auto insertion_index = std::min(target_index, track->clips.size());
    track->clips.insert(track->clips.begin() + static_cast<std::ptrdiff_t>(insertion_index),
                        std::move(moving));
    return true;
}

double Project::evaluate_keyframe(const Clip& clip, KeyframeProperty property,
                                  std::int64_t clip_elapsed_ms, double default_value) const noexcept {
    const Keyframe* prev = nullptr;
    const Keyframe* next = nullptr;
    for (const auto& kf : clip.keyframes) {
        if (kf.property != property) continue;
        if (kf.time_ms <= clip_elapsed_ms) {
            if (!prev || kf.time_ms >= prev->time_ms) prev = &kf;
        } else {
            if (!next || kf.time_ms < next->time_ms) next = &kf;
        }
    }
    if (!prev && !next) return default_value;
    if (!prev) return next->value;
    if (!next || next->time_ms <= prev->time_ms) return prev->value;

    const double span = static_cast<double>(next->time_ms - prev->time_ms);
    double t = std::clamp(static_cast<double>(clip_elapsed_ms - prev->time_ms) / span, 0.0, 1.0);
    if (prev->easing == EasingKind::EaseInOut) {
        t = t * t * (3.0 - 2.0 * t);
    }
    return prev->value + (next->value - prev->value) * t;
}

std::vector<ActiveClip> Project::active_visual_clips_at(std::int64_t timeline_ms) const {
    std::vector<ActiveClip> result;
    if (timeline_ms < 0) return result;
    for (const auto& track : tracks_) {
        if (track.kind == TrackKind::Audio || !track.visible) continue;
        for (const auto& clip : track.clips) {
            const auto duration = clip.source_out_ms - clip.source_in_ms;
            if (clip.timeline_start_ms <= timeline_ms &&
                !add_would_overflow(clip.timeline_start_ms, duration) &&
                timeline_ms < clip.timeline_start_ms + duration) {
                const MediaAsset* asset = find_media(clip.media_id);
                if (!asset || asset->kind == MediaKind::Audio) continue;
                const auto elapsed = timeline_ms - clip.timeline_start_ms;
                result.push_back(ActiveClip{&track, &clip, asset, elapsed, clip.source_in_ms + elapsed});
            }
        }
    }
    return result;
}

std::vector<ActiveClip> Project::active_audio_clips_at(std::int64_t timeline_ms) const {
    std::vector<ActiveClip> result;
    if (timeline_ms < 0) return result;
    const bool any_solo = std::any_of(tracks_.begin(), tracks_.end(),
        [](const Track& t) { return t.solo; });
    for (const auto& track : tracks_) {
        if (any_solo) {
            if (!track.solo) continue;
        } else if (track.muted) {
            continue;
        }
        for (const auto& clip : track.clips) {
            const auto duration = clip.source_out_ms - clip.source_in_ms;
            if (clip.timeline_start_ms <= timeline_ms &&
                !add_would_overflow(clip.timeline_start_ms, duration) &&
                timeline_ms < clip.timeline_start_ms + duration) {
                const MediaAsset* asset = find_media(clip.media_id);
                if (!asset || asset->kind == MediaKind::Image) continue;
                const auto elapsed = timeline_ms - clip.timeline_start_ms;
                result.push_back(ActiveClip{&track, &clip, asset, elapsed, clip.source_in_ms + elapsed});
            }
        }
    }
    return result;
}

std::int64_t Project::snap_time(std::int64_t candidate_ms, std::int64_t tolerance_ms,
                                const std::string& ignore_clip_id,
                                std::int64_t playhead_ms) const noexcept {
    if (candidate_ms < 0) candidate_ms = 0;
    if (tolerance_ms <= 0) return candidate_ms;

    std::int64_t best = candidate_ms;
    std::int64_t best_dist = tolerance_ms + 1;
    auto consider = [&](std::int64_t anchor) {
        if (anchor < 0) return;
        const std::int64_t dist = std::abs(candidate_ms - anchor);
        if (dist <= tolerance_ms && dist < best_dist) {
            best = anchor;
            best_dist = dist;
        }
    };

    consider(0);
    if (playhead_ms >= 0) consider(playhead_ms);
    for (const auto& track : tracks_) {
        for (const auto& clip : track.clips) {
            if (!ignore_clip_id.empty() && clip.id == ignore_clip_id) continue;
            consider(clip.timeline_start_ms);
            const auto dur = clip.source_out_ms - clip.source_in_ms;
            if (!add_would_overflow(clip.timeline_start_ms, dur)) {
                consider(clip.timeline_start_ms + dur);
            }
        }
    }
    return best;
}

std::int64_t Project::duration_ms() const noexcept {
    std::int64_t longest = 0;
    for (const auto& track : tracks_) {
        for (const auto& clip : track.clips) {
            const auto clip_duration = clip.source_out_ms - clip.source_in_ms;
            if (clip.timeline_start_ms < 0 || add_would_overflow(clip.timeline_start_ms, clip_duration))
                return std::numeric_limits<std::int64_t>::max();
            const auto end = clip.timeline_start_ms + clip_duration;
            longest = std::max(longest, end);
        }
    }
    return longest;
}

bool Project::validate(std::string* error) const {
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return false;
    };

    std::unordered_set<std::string> media_ids;
    for (const auto& asset : media_) {
        if (asset.id.empty() || asset.uri.empty() || !valid(asset.kind) ||
            asset.duration_ms < 0 || asset.width < 0 || asset.height < 0)
            return fail("A media asset has invalid identity, type, or metadata.");
        if (!media_ids.insert(asset.id).second)
            return fail("Media asset IDs must be unique.");
    }

    std::unordered_set<std::string> track_ids;
    std::unordered_set<std::string> clip_ids;
    for (const auto& track : tracks_) {
        if (track.id.empty() || !valid(track.kind))
            return fail("A track has an invalid ID or type.");
        if (!track_ids.insert(track.id).second)
            return fail("Track IDs must be unique.");
        for (const auto& clip : track.clips) {
            if (clip.id.empty() || !clip_ids.insert(clip.id).second)
                return fail("Clip IDs must be unique across the project.");
            const auto* asset = find_media(clip.media_id);
            if (!asset) return fail("A clip refers to missing media.");
            if (!tracks_compatible(track.kind, asset->kind))
                return fail("A clip's media type is incompatible with its track.");
            if (clip.source_in_ms < 0 || clip.source_out_ms <= clip.source_in_ms ||
                clip.source_out_ms > asset->duration_ms || clip.timeline_start_ms < 0)
                return fail("A clip has an invalid source range or timeline position.");
            const auto clip_duration = clip.source_out_ms - clip.source_in_ms;
            if (add_would_overflow(clip.timeline_start_ms, clip_duration))
                return fail("A clip's timeline end exceeds the supported time range.");
            if (!std::isfinite(clip.volume) || clip.volume < 0.0 || clip.volume > 4.0)
                return fail("A clip volume must be between 0 and 4.");
            if (!valid(clip.incoming_transition.kind) || !valid(clip.animation.kind) ||
                clip.incoming_transition.duration_ms < 0 ||
                clip.incoming_transition.duration_ms > clip_duration ||
                clip.animation.duration_ms < 0 || clip.animation.duration_ms > clip_duration ||
                clip.incoming_transition.fade_in_ms < 0 ||
                clip.incoming_transition.fade_in_ms > clip_duration ||
                clip.incoming_transition.fade_out_ms < 0 ||
                clip.incoming_transition.fade_out_ms > clip_duration ||
                (clip.incoming_transition.kind == TransitionKind::None &&
                 clip.incoming_transition.duration_ms != 0) ||
                (clip.animation.kind == AnimationKind::None && clip.animation.duration_ms != 0) ||
                (track.kind == TrackKind::Audio && (clip.animation.kind != AnimationKind::None ||
                 clip.animation.duration_ms != 0 || clip.incoming_transition.fade_in_ms != 0 ||
                 clip.incoming_transition.fade_out_ms != 0 || !clip.keyframes.empty())))
                return fail("A clip has invalid transition, animation, or fade settings.");
            for (const auto& kf : clip.keyframes) {
                if (!valid(kf.property) || !valid(kf.easing) || !std::isfinite(kf.value) ||
                    kf.time_ms < 0 || kf.time_ms > clip_duration)
                    return fail("A clip has an invalid keyframe.");
            }
        }
    }
    if (error) error->clear();
    return true;
}

Track* Project::find_track(const std::string& id) noexcept {
    const auto it = std::find_if(tracks_.begin(), tracks_.end(),
        [&](const Track& track) { return track.id == id; });
    return it == tracks_.end() ? nullptr : &*it;
}
const Track* Project::find_track(const std::string& id) const noexcept {
    const auto it = std::find_if(tracks_.begin(), tracks_.end(),
        [&](const Track& track) { return track.id == id; });
    return it == tracks_.end() ? nullptr : &*it;
}
Clip* Project::find_clip(Track& track, const std::string& id) noexcept {
    const auto it = std::find_if(track.clips.begin(), track.clips.end(),
        [&](const Clip& clip) { return clip.id == id; });
    return it == track.clips.end() ? nullptr : &*it;
}
const MediaAsset* Project::find_media(const std::string& id) const noexcept {
    const auto it = std::find_if(media_.begin(), media_.end(),
        [&](const MediaAsset& asset) { return asset.id == id; });
    return it == media_.end() ? nullptr : &*it;
}

} // namespace vecut
