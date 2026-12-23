#include "vecut/project.h"

#include <algorithm>
#include <cassert>
#include <string>

using namespace vecut;

int main() {
    Project project("Engine tests");

    MediaAsset media;
    media.id = "media-1";
    media.uri = "file:///sample.mp4";
    media.display_name = "sample.mp4";
    media.kind = MediaKind::Video;
    media.duration_ms = 10000;
    assert(project.add_media(media));
    assert(project.update_media_info("media-1", 10000, 1920, 1080));
    assert(project.media().front().width == 1920);
    assert(project.media().front().height == 1080);
    assert(!project.update_media_info("missing-media", 1000, 10, 10));
    assert(!project.update_media_info("media-1", -1, 10, 10));
    MediaAsset invalid_dimensions = media;
    invalid_dimensions.id = "invalid-dimensions";
    invalid_dimensions.width = -1;
    assert(!project.add_media(invalid_dimensions));

    Track track;
    track.id = "video-1";
    track.name = "Video 1";
    track.kind = TrackKind::Video;
    assert(project.add_track(track));

    Track audio_id_track;
    audio_id_track.id = "audio-id-test";
    audio_id_track.kind = TrackKind::Audio;
    assert(project.add_track(audio_id_track));

    Clip first;
    first.id = "clip-1";
    first.media_id = media.id;
    first.source_in_ms = 0;
    first.source_out_ms = 4000;
    assert(project.add_clip("video-1", first));
    Clip duplicate_across_tracks = first;
    assert(!project.add_clip("audio-id-test", duplicate_across_tracks));
    Clip invalid_volume = first;
    invalid_volume.id = "invalid-volume";
    invalid_volume.volume = 5.0;
    assert(!project.add_clip("video-1", invalid_volume));
    assert(project.tracks().front().clips.back().timeline_start_ms == 0);

    Clip second = first;
    second.id = "clip-2";
    second.source_in_ms = 4000;
    second.source_out_ms = 8000;
    assert(project.add_clip("video-1", second));
    assert(project.tracks().front().clips.back().timeline_start_ms == 4000);

    Clip third = first;
    third.id = "clip-3";
    third.source_in_ms = 8000;
    third.source_out_ms = 10000;
    assert(project.add_clip("video-1", third));
    assert(project.tracks().front().clips.back().timeline_start_ms == 8000);

    // Moving a clip to the final index must remain within vector bounds.
    assert(project.move_clip("video-1", "clip-1", 2));
    assert(project.tracks().front().clips.back().id == "clip-1");

    // Moving the last clip to the first index and a no-op move both work.
    assert(project.move_clip("video-1", "clip-1", 0));
    assert(project.tracks().front().clips.front().id == "clip-1");
    assert(project.move_clip("video-1", "clip-1", 0));
    assert(!project.move_clip("video-1", "missing", 0));

    assert(project.trim_clip("video-1", "clip-1", 500, 3500));
    assert(!project.trim_clip("video-1", "clip-1", -1, 3500));

    assert(project.set_clip_volume("video-1", "clip-1", 0.65));
    assert(project.tracks().front().clips.front().volume == 0.65);
    assert(project.set_clip_volume("video-1", "clip-1", 0.0));
    assert(!project.set_clip_volume("video-1", "clip-1", 4.1));
    assert(!project.set_clip_volume("video-1", "missing", 1.0));

    assert(project.set_transition("video-1", "clip-1",
                                  Transition{TransitionKind::Fade, 500}));
    assert(!project.set_transition("video-1", "clip-1",
                                   Transition{TransitionKind::Fade, 5000}));
    assert(project.set_clip_animation("video-1", "clip-1", ClipAnimation{AnimationKind::ZoomIn, 800}));
    assert(!project.set_clip_animation("video-1", "clip-1", ClipAnimation{AnimationKind::ZoomOut, 9000}));
    auto transition_with_fades = project.tracks().front().clips.front().incoming_transition;
    transition_with_fades.fade_in_ms = 300;
    transition_with_fades.fade_out_ms = 450;
    assert(project.set_transition("video-1", "clip-1", transition_with_fades));
    assert(project.tracks().front().clips.front().incoming_transition.fade_in_ms == 300);
    assert(project.tracks().front().clips.front().incoming_transition.fade_out_ms == 450);
    transition_with_fades.fade_in_ms = 5000;
    assert(!project.set_transition("video-1", "clip-1", transition_with_fades));

    const auto right_id = project.split_clip("video-1", "clip-1", 2000);
    assert(right_id.has_value());
    assert(project.tracks().front().clips.size() == 4);
    const auto& split_clips = project.tracks().front().clips;
    const auto right_clip = std::find_if(split_clips.begin(), split_clips.end(),
        [&](const Clip& clip) { return clip.id == *right_id; });
    assert(right_clip != split_clips.end());
    assert(right_clip->timeline_start_ms == 1500);
    assert(project.move_clip_to_time("video-1", "clip-1", 12000));
    assert(!project.move_clip_to_time("video-1", "missing", 0));
    assert(!project.move_clip_to_time("video-1", "clip-1", -1));

    std::string error;
    assert(project.validate(&error));
    assert(error.empty());

    Project generated_id_project("Generated ID collision");
    MediaAsset generated_media = media;
    generated_media.id = "generated-media";
    assert(generated_id_project.add_media(generated_media));
    Track generated_track;
    generated_track.id = "generated-track";
    assert(generated_id_project.add_track(generated_track));
    Clip generated_clip;
    generated_clip.id = "caller-id";
    generated_clip.media_id = generated_media.id;
    generated_clip.source_out_ms = 5000;
    assert(generated_id_project.add_clip("generated-track", generated_clip));
    Clip reserved_generated_id = generated_clip;
    reserved_generated_id.id = "vc-1";
    reserved_generated_id.source_in_ms = 5000;
    reserved_generated_id.source_out_ms = 10000;
    assert(generated_id_project.add_clip("generated-track", reserved_generated_id));
    const auto generated_split = generated_id_project.split_clip("generated-track", "caller-id", 2500);
    assert(generated_split.has_value());
    assert(*generated_split != "vc-1");
    assert(generated_id_project.validate(&error));

    Project invalid_enum_project("Invalid enum");
    MediaAsset enum_media = media;
    enum_media.id = "enum-media";
    assert(invalid_enum_project.add_media(enum_media));
    Track enum_track;
    enum_track.id = "enum-track";
    assert(invalid_enum_project.add_track(enum_track));
    Clip enum_clip;
    enum_clip.id = "enum-clip";
    enum_clip.media_id = enum_media.id;
    enum_clip.source_out_ms = 1000;
    assert(invalid_enum_project.add_clip("enum-track", enum_clip));
    const_cast<std::vector<Track>&>(invalid_enum_project.tracks()).front().clips.front()
        .incoming_transition.kind = static_cast<TransitionKind>(999);
    assert(!invalid_enum_project.validate(&error));
    assert(project.duration_ms() >= 12000);

    assert(project.remove_clip("video-1", *right_id));
    assert(!project.remove_clip("video-1", *right_id));

    Project still_project("Still image clip test");
    MediaAsset still;
    still.id = "still-1";
    still.uri = "file:///still.png";
    still.display_name = "still.png";
    still.kind = MediaKind::Image;
    still.duration_ms = 5000;
    assert(still_project.add_media(still));

    Track still_track;
    still_track.id = "still-video";
    still_track.kind = TrackKind::Video;
    assert(still_project.add_track(still_track));
    Track overlay_track;
    overlay_track.id = "overlay-1";
    overlay_track.kind = TrackKind::Overlay;
    assert(still_project.add_track(overlay_track));

    Clip still_clip;
    still_clip.id = "still-clip";
    still_clip.media_id = still.id;
    still_clip.source_in_ms = 0;
    still_clip.source_out_ms = 5000;
    Track invalid_prepopulated_track;
    invalid_prepopulated_track.id = "prepopulated";
    invalid_prepopulated_track.clips.push_back(still_clip);
    assert(!still_project.add_track(invalid_prepopulated_track));
    assert(still_project.add_clip("still-video", still_clip));
    assert(still_project.set_clip_animation("still-video", "still-clip", ClipAnimation{AnimationKind::PanLeft, 1000}));
    auto still_transition = still_project.tracks().front().clips.front().incoming_transition;
    still_transition.fade_in_ms = 250;
    still_transition.fade_out_ms = 250;
    assert(still_project.set_transition("still-video", "still-clip", still_transition));
    Clip overlay_clip = still_clip;
    overlay_clip.id = "overlay-clip";
    assert(still_project.add_clip("overlay-1", overlay_clip));
    assert(still_project.set_clip_animation("overlay-1", "overlay-clip", ClipAnimation{AnimationKind::RotateClockwise, 700}));

    // Track/media compatibility is enforced by the engine, not only the UI.
    Track audio_track;
    audio_track.id = "audio-only";
    audio_track.kind = TrackKind::Audio;
    assert(still_project.add_track(audio_track));
    Clip invalid_audio_clip = still_clip;
    invalid_audio_clip.id = "invalid-audio-track-clip";
    assert(!still_project.add_clip("audio-only", invalid_audio_clip));

    MediaAsset audio;
    audio.id = "audio-1";
    audio.uri = "file:///audio.wav";
    audio.display_name = "audio.wav";
    audio.kind = MediaKind::Audio;
    audio.duration_ms = 3000;
    assert(still_project.add_media(audio));
    Clip invalid_video_clip;
    invalid_video_clip.id = "invalid-video-track-clip";
    invalid_video_clip.media_id = audio.id;
    invalid_video_clip.source_out_ms = 1000;
    assert(!still_project.add_clip("still-video", invalid_video_clip));

    // Cross-track clip movement, track controls, and snapping
    assert(still_project.rename_track("still-video", "Main Video"));
    assert(still_project.tracks().front().name == "Main Video");
    assert(!still_project.rename_track("still-video", ""));
    assert(still_project.set_track_visible("still-video", false));
    assert(still_project.active_visual_clips_at(500).size() == 1); // only overlay-1 is visible
    assert(still_project.set_track_visible("still-video", true));
    assert(still_project.active_visual_clips_at(500).size() == 2);

    assert(still_project.move_clip_to_track("still-video", "still-clip", "overlay-1", 1200));
    assert(still_project.tracks().front().clips.empty());
    assert(!still_project.move_clip_to_track("overlay-1", "still-clip", "audio-only", 0));

    // Solo / mute audio evaluation
    MediaAsset audio2 = audio;
    audio2.id = "audio-2";
    assert(still_project.add_media(audio2));
    Track audio_track2;
    audio_track2.id = "audio-2-track";
    audio_track2.kind = TrackKind::Audio;
    assert(still_project.add_track(audio_track2));
    Clip a1;
    a1.id = "a1";
    a1.media_id = audio.id;
    a1.source_out_ms = 2000;
    a1.timeline_start_ms = 0;
    Clip a2 = a1;
    a2.id = "a2";
    a2.media_id = audio2.id;
    assert(still_project.add_clip("audio-only", a1));
    assert(still_project.add_clip("audio-2-track", a2));
    assert(still_project.active_audio_clips_at(500).size() == 2);
    assert(still_project.set_track_muted("audio-only", true));
    assert(still_project.active_audio_clips_at(500).size() == 1);
    assert(still_project.set_track_solo("audio-only", true));
    assert(still_project.active_audio_clips_at(500).size() == 1);
    assert(still_project.active_audio_clips_at(500).front().track->id == "audio-only");
    assert(still_project.set_track_solo("audio-only", false));
    assert(still_project.set_track_muted("audio-only", false));

    // Keyframes + split clamping + validation
    std::vector<Keyframe> kfs = {
        {KeyframeProperty::Scale, 0, 1.0, EasingKind::Linear},
        {KeyframeProperty::Scale, 2000, 2.0, EasingKind::Linear},
        {KeyframeProperty::Opacity, 0, 0.0, EasingKind::EaseInOut},
        {KeyframeProperty::Opacity, 1000, 1.0, EasingKind::Linear},
    };
    assert(still_project.set_clip_keyframes("overlay-1", "still-clip", kfs));
    assert(!still_project.set_clip_keyframes("audio-only", "a1", kfs));
    const auto& kf_clip = still_project.tracks()[1].clips.back();
    assert(std::abs(still_project.evaluate_keyframe(kf_clip, KeyframeProperty::Scale, 1000, 1.0) - 1.5) < 1e-6);
    assert(std::abs(still_project.evaluate_keyframe(kf_clip, KeyframeProperty::Opacity, 500, 1.0) - 0.5) < 1e-6);

    // Split clip with fade/animation longer than half and keyframes across split
    assert(still_project.set_clip_animation("overlay-1", "still-clip", ClipAnimation{AnimationKind::ZoomIn, 4000}));
    assert(still_project.set_transition("overlay-1", "still-clip", Transition{TransitionKind::Fade, 3000, 2500, 2500}));
    const auto split_kf_right = still_project.split_clip("overlay-1", "still-clip", 1500);
    assert(split_kf_right.has_value());
    assert(still_project.validate(&error));

    // Snapping to clip boundaries and playhead
    assert(still_project.snap_time(1180, 50, "overlay-clip", 3000) == 1200);
    assert(still_project.snap_time(2970, 50, "", 3000) == 3000);

    // update_media_info cannot shrink duration below existing clip source_out_ms
    assert(!still_project.update_media_info("still-1", 1000, 100, 100));
    assert(still_project.update_media_info("still-1", 5000, 800, 600));

    // Track reorder & remove
    assert(still_project.move_track("audio-2-track", 0));
    assert(still_project.tracks().front().id == "audio-2-track");
    assert(still_project.remove_track("audio-2-track"));
    assert(still_project.validate(&error));

    return 0;
}
