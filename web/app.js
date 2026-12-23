(() => {
  'use strict';

  const $ = (id) => document.getElementById(id);

  const FILTER_CSS = {
    none: 'none',
    monochrome: 'grayscale(100%)',
    warm: 'sepia(35%) saturate(130%) brightness(103%)',
    cool: 'hue-rotate(15deg) saturate(95%) brightness(98%)',
    sepia: 'sepia(100%)',
    vintage: 'sepia(45%) contrast(112%) saturate(80%)',
    invert: 'invert(100%)',
    contrast: 'contrast(135%)',
  };

  const state = {
    media: [],
    tracks: [
      { id: 'video-1', name: 'Video 1', kind: 'video', muted: false, visible: true, clips: [] },
      { id: 'audio-1', name: 'Audio 1', kind: 'audio', muted: false, visible: true, clips: [] },
    ],
    selected: null,
    currentTime: 0,
    zoom: 80,
    snap: true,
    filter: 'none',
    playing: false,
    duration: 0,
    raf: 0,
    lastTick: 0,
    pendingMedia: [],
    undoStack: [],
    redoStack: [],
  };

  const els = {
    mediaInput: $('mediaInput'),
    mediaList: $('mediaList'),
    mediaDrop: $('mediaDrop'),
    video: $('videoPreview'),
    audio: $('audioPreview'),
    image: $('imagePreview'),
    stage: $('previewStage'),
    rows: $('trackRows'),
    ruler: $('rulerInner'),
    content: $('timelineContent'),
    scroll: $('timelineScroll'),
    playhead: $('playhead'),
    inspector: $('inspectorContent'),
    undoBtn: $('undoBtn'),
    redoBtn: $('redoBtn'),
    snapBtn: $('snapBtn'),
    filterSelect: $('filterSelect'),
  };

  let toastTimer = 0;
  function toast(message) {
    const node = $('toast');
    node.textContent = message;
    node.classList.add('show');
    clearTimeout(toastTimer);
    toastTimer = setTimeout(() => node.classList.remove('show'), 2400);
  }

  function uid(prefix) {
    return `${prefix}-${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 7)}`;
  }

  function fmt(ms) {
    ms = Math.max(0, Math.floor(ms || 0));
    const m = Math.floor(ms / 60000);
    const s = Math.floor(ms / 1000) % 60;
    const mmm = ms % 1000;
    return `${String(m).padStart(2, '0')}:${String(s).padStart(2, '0')}.${String(mmm).padStart(3, '0')}`;
  }

  function durationLabel(ms) {
    return fmt(ms).slice(0, 5);
  }

  function mediaById(id) {
    return state.media.find((m) => m.id === id);
  }

  function selectedClip() {
    if (!state.selected) return null;
    const track = state.tracks.find((t) => t.id === state.selected.trackId);
    const clip = track && track.clips.find((c) => c.id === state.selected.clipId);
    return clip ? { track, clip, media: mediaById(clip.mediaId) } : null;
  }

  function cloneTracks(tracks) {
    return tracks.map((t) => ({
      ...t,
      clips: t.clips.map((c) => ({ ...c })),
    }));
  }

  function updateHistoryButtons() {
    if (els.undoBtn) els.undoBtn.disabled = state.undoStack.length === 0;
    if (els.redoBtn) els.redoBtn.disabled = state.redoStack.length === 0;
  }

  function pushUndo() {
    state.undoStack.push({
      tracks: cloneTracks(state.tracks),
      selected: state.selected ? { ...state.selected } : null,
    });
    if (state.undoStack.length > 50) state.undoStack.shift();
    state.redoStack = [];
    updateHistoryButtons();
  }

  function undo() {
    if (!state.undoStack.length) return;
    stopPlayback();
    state.redoStack.push({
      tracks: cloneTracks(state.tracks),
      selected: state.selected ? { ...state.selected } : null,
    });
    const snap = state.undoStack.pop();
    state.tracks = cloneTracks(snap.tracks);
    state.selected = snap.selected;
    updateHistoryButtons();
    renderAll();
    toast('Undo complete.');
  }

  function redo() {
    if (!state.redoStack.length) return;
    stopPlayback();
    state.undoStack.push({
      tracks: cloneTracks(state.tracks),
      selected: state.selected ? { ...state.selected } : null,
    });
    const snap = state.redoStack.pop();
    state.tracks = cloneTracks(snap.tracks);
    state.selected = snap.selected;
    updateHistoryButtons();
    renderAll();
    toast('Redo complete.');
  }

  function snapTime(candidateMs, ignoreClipId) {
    const clean = Math.max(0, Math.round(candidateMs));
    if (!state.snap) return clean;
    const toleranceMs = Math.round(12000 / state.zoom);
    let best = clean;
    let bestDist = toleranceMs + 1;
    const consider = (anchor) => {
      if (anchor < 0) return;
      const dist = Math.abs(clean - anchor);
      if (dist <= toleranceMs && dist < bestDist) {
        best = anchor;
        bestDist = dist;
      }
    };
    consider(0);
    consider(state.currentTime);
    state.tracks.forEach((t) => {
      t.clips.forEach((c) => {
        if (c.id === ignoreClipId) return;
        consider(c.start);
        consider(c.start + (c.out - c.in));
      });
    });
    return best;
  }

  function projectDuration() {
    let end = 0;
    state.tracks.forEach((t) =>
      t.clips.forEach((c) => {
        end = Math.max(end, c.start + c.out - c.in);
      })
    );
    return end;
  }

  function timelineWidth() {
    return Math.max(700, (projectDuration() / 1000) * state.zoom + 220);
  }

  function applyPreviewFilter() {
    const cssFilter = FILTER_CSS[state.filter] || 'none';
    els.video.style.filter = cssFilter;
    els.image.style.filter = cssFilter;
  }

  function renderMedia() {
    $('mediaCount').textContent = state.media.length;
    els.mediaList.innerHTML = '';
    if (!state.media.length) {
      els.mediaList.innerHTML = '<div class="empty-state">Your imported files will appear here.</div>';
      return;
    }
    state.media.forEach((m) => {
      const item = document.createElement('div');
      item.className = 'media-item' + (state.selected && state.selected.mediaId === m.id ? ' active' : '');
      item.draggable = true;

      const thumb = document.createElement('div');
      thumb.className = 'media-thumb';
      thumb.textContent = m.kind === 'video' ? '▶' : m.kind === 'audio' ? '♫' : '▧';
      if (m.kind === 'image') {
        const im = document.createElement('img');
        im.src = m.url;
        thumb.textContent = '';
        thumb.append(im);
      }

      const info = document.createElement('div');
      info.className = 'media-info';
      const name = document.createElement('strong');
      name.textContent = m.name;
      const meta = document.createElement('span');
      meta.textContent = `${m.kind.toUpperCase()} · ${m.duration ? durationLabel(m.duration) : 'Duration unknown'}`;
      info.append(name, meta);

      const add = document.createElement('button');
      add.className = 'media-add';
      add.textContent = '+';
      add.title = 'Add to timeline';
      add.addEventListener('click', (e) => {
        e.stopPropagation();
        addMediaToTimeline(m.id);
      });

      item.append(thumb, info, add);
      item.addEventListener('click', () => selectMedia(m.id));
      item.addEventListener('dragstart', (e) => {
        e.dataTransfer.setData('text/vecut-media', m.id);
        e.dataTransfer.effectAllowed = 'copy';
      });
      els.mediaList.append(item);
    });
  }

  function selectMedia(id) {
    const m = mediaById(id);
    if (!m) return;
    state.selected = { mediaId: id };
    showMediaPreview(m);
    renderMedia();
    renderInspector();
  }

  function hidePreviews() {
    els.video.pause();
    els.audio.pause();
    els.video.hidden = true;
    els.audio.hidden = true;
    els.image.hidden = true;
    const placeholder = els.stage.querySelector('.preview-placeholder');
    if (placeholder) placeholder.hidden = false;
  }

  function showMediaPreview(m) {
    stopPlayback();
    hidePreviews();
    const placeholder = els.stage.querySelector('.preview-placeholder');
    if (placeholder) placeholder.hidden = true;
    if (m.kind === 'video') {
      els.video.src = m.url;
      els.video.hidden = false;
      els.video.currentTime = 0;
    } else if (m.kind === 'audio') {
      els.audio.src = m.url;
      els.audio.hidden = false;
      els.audio.currentTime = 0;
      if (placeholder) {
        placeholder.hidden = false;
        placeholder.innerHTML = '<div class="play-symbol">♫</div><strong></strong><span>Audio preview</span>';
        placeholder.querySelector('strong').textContent = m.name;
      }
    } else {
      els.image.src = m.url;
      els.image.hidden = false;
    }
    applyPreviewFilter();
    $('previewStatus').textContent = m.name;
    $('currentTime').textContent = '00:00.000';
  }

  function importFiles(files) {
    Array.from(files || []).forEach((file) => {
      if (!file.type.startsWith('video/') && !file.type.startsWith('audio/') && !file.type.startsWith('image/')) return;
      const kind = file.type.startsWith('video/') ? 'video' : file.type.startsWith('audio/') ? 'audio' : 'image';
      const saved = state.pendingMedia.find((x) => x.name === file.name && x.kind === kind);
      if (saved) state.pendingMedia = state.pendingMedia.filter((x) => x.id !== saved.id);

      const media = {
        id: saved ? saved.id : uid('media'),
        name: file.name,
        file,
        url: URL.createObjectURL(file),
        kind,
        duration: kind === 'image' ? 5000 : 0,
        size: file.size,
        width: 0,
        height: 0,
      };
      state.media.push(media);

      if (kind === 'image') {
        const im = new Image();
        im.onload = () => {
          media.width = im.naturalWidth;
          media.height = im.naturalHeight;
        };
        im.src = media.url;
      } else {
        const probe = document.createElement(kind);
        probe.preload = 'metadata';
        probe.onloadedmetadata = () => {
          media.duration = Math.round(probe.duration * 1000) || 0;
          renderMedia();
        };
        probe.onerror = () => toast('Could not read media metadata: ' + media.name);
        probe.src = media.url;
      }
    });
    renderMedia();
    if (files && files.length) toast('Imported media. Add a file to the timeline to begin.');
  }

  function ensureTrack(kind) {
    let track = state.tracks.find((t) => t.kind === kind);
    if (!track) {
      const count = state.tracks.filter((t) => t.kind === kind).length + 1;
      track = {
        id: uid(kind),
        name: `${kind === 'audio' ? 'Audio' : kind === 'overlay' ? 'Overlay' : 'Video'} ${count}`,
        kind,
        muted: false,
        visible: true,
        clips: [],
      };
      state.tracks.push(track);
    }
    return track;
  }

  function addMediaToTimeline(id, trackId, startMs) {
    const m = mediaById(id);
    if (!m) return false;
    const track = trackId
      ? state.tracks.find((t) => t.id === trackId)
      : ensureTrack(m.kind === 'audio' ? 'audio' : 'video');
    if (!track) return false;
    if ((track.kind === 'audio') !== (m.kind === 'audio')) {
      toast('Audio goes on audio tracks; video and images go on video tracks.');
      return false;
    }
    pushUndo();
    const end = track.clips.reduce((n, c) => Math.max(n, c.start + c.out - c.in), 0);
    const clip = {
      id: uid('clip'),
      mediaId: id,
      in: 0,
      out: m.duration || 5000,
      start: typeof startMs === 'number' ? Math.max(0, startMs) : end,
      volume: 1,
      fadeInMs: 0,
      fadeOutMs: 0,
      animation: 'none',
    };
    track.clips.push(clip);
    state.selected = { trackId: track.id, clipId: clip.id, mediaId: id };
    showMediaPreview(m);
    renderAll();
    toast(`Added ${m.name} to ${track.name}.`);
    return true;
  }

  function renderTimeline() {
    state.duration = projectDuration();
    const width = timelineWidth();
    els.content.style.width = width + 'px';
    els.ruler.style.width = Math.max(500, width - 100) + 'px';
    els.ruler.style.backgroundSize = state.zoom + 'px 100%';
    els.ruler.innerHTML = '';

    const step = state.zoom < 45 ? 5 : state.zoom < 90 ? 2 : 1;
    const seconds = Math.ceil((state.duration / 1000 + 10) / step) * step;
    for (let s = 0; s <= seconds; s += step) {
      const tick = document.createElement('span');
      tick.className = 'ruler-tick';
      tick.style.left = s * state.zoom + 'px';
      tick.textContent = s + 's';
      els.ruler.append(tick);
    }

    els.rows.innerHTML = '';
    state.tracks.forEach((track) => {
      const row = document.createElement('div');
      row.className = 'track-row';

      const label = document.createElement('div');
      label.className = 'track-label';
      const strong = document.createElement('strong');
      strong.textContent = track.name;
      const small = document.createElement('span');
      small.textContent = track.kind.toUpperCase();

      const toggles = document.createElement('div');
      toggles.className = 'track-toggles';
      const muteBtn = document.createElement('button');
      muteBtn.className = 'track-toggle' + (track.muted ? ' muted' : '');
      muteBtn.textContent = 'M';
      muteBtn.title = 'Mute track';
      muteBtn.addEventListener('click', () => {
        pushUndo();
        track.muted = !track.muted;
        renderTimeline();
      });
      toggles.append(muteBtn);

      if (track.kind !== 'audio') {
        const visBtn = document.createElement('button');
        visBtn.className = 'track-toggle' + (track.visible !== false ? ' on' : '');
        visBtn.textContent = 'V';
        visBtn.title = 'Toggle track visibility';
        visBtn.addEventListener('click', () => {
          pushUndo();
          track.visible = track.visible === false;
          renderTimeline();
        });
        toggles.append(visBtn);
      }

      label.append(strong, small, toggles);

      const lane = document.createElement('div');
      lane.className = 'track-lane';
      lane.style.backgroundSize = state.zoom + 'px 100%';

      lane.addEventListener('dragover', (e) => {
        if (e.dataTransfer.types.includes('text/vecut-media') || e.dataTransfer.types.includes('text/vecut-clip')) {
          e.preventDefault();
          lane.classList.add('drag-over');
        }
      });
      lane.addEventListener('dragleave', () => lane.classList.remove('drag-over'));
      lane.addEventListener('drop', (e) => {
        e.preventDefault();
        lane.classList.remove('drag-over');
        const rect = lane.getBoundingClientRect();
        const dropMs = snapTime(((e.clientX - rect.left + els.scroll.scrollLeft) / state.zoom) * 1000, null);

        const mediaId = e.dataTransfer.getData('text/vecut-media');
        if (mediaId) {
          addMediaToTimeline(mediaId, track.id, dropMs);
          return;
        }

        const clipPayload = e.dataTransfer.getData('text/vecut-clip');
        if (clipPayload) {
          try {
            const data = JSON.parse(clipPayload);
            const source = state.tracks.find((t) => t.id === data.trackId);
            const moving = source && source.clips.find((c) => c.id === data.clipId);
            if (!moving) return;
            const movingMedia = mediaById(moving.mediaId);
            if (!movingMedia || (track.kind === 'audio') !== (movingMedia.kind === 'audio')) {
              toast('Incompatible track type.');
              return;
            }
            pushUndo();
            source.clips = source.clips.filter((c) => c.id !== moving.id);
            moving.start = snapTime(((e.clientX - rect.left + els.scroll.scrollLeft) / state.zoom) * 1000, moving.id);
            track.clips.push(moving);
            state.selected = { trackId: track.id, clipId: moving.id, mediaId: moving.mediaId };
            renderAll();
          } catch (_) {}
        }
      });

      lane.addEventListener('click', (e) => {
        const rect = lane.getBoundingClientRect();
        state.currentTime = Math.max(0, Math.round(((e.clientX - rect.left + els.scroll.scrollLeft) / state.zoom) * 1000));
        const chosen = selectedClip();
        if (chosen && chosen.media) {
          const player = chosen.media.kind === 'video' ? els.video : chosen.media.kind === 'audio' ? els.audio : null;
          if (player) player.currentTime = Math.max(0, (chosen.clip.in + state.currentTime - chosen.clip.start) / 1000);
        }
        stopPlayback();
        renderTimeline();
      });

      track.clips.forEach((clip) => {
        const m = mediaById(clip.mediaId);
        const block = document.createElement('div');
        const kindClass = m ? m.kind : track.kind;
        block.className = `timeline-clip ${kindClass}${state.selected && state.selected.clipId === clip.id ? ' selected' : ''}`;
        block.style.left = (clip.start / 1000) * state.zoom + 'px';
        block.style.width = Math.max(12, ((clip.out - clip.in) / 1000) * state.zoom) + 'px';
        block.draggable = true;

        const title = document.createElement('strong');
        title.textContent = m ? m.name : '(Missing media)';
        const meta = document.createElement('small');
        meta.textContent = durationLabel(clip.out - clip.in);
        block.append(title, meta);

        block.addEventListener('click', (e) => {
          e.stopPropagation();
          selectClip(track.id, clip.id);
        });
        block.addEventListener('dragstart', (e) => {
          e.dataTransfer.setData('text/vecut-clip', JSON.stringify({ trackId: track.id, clipId: clip.id }));
          e.dataTransfer.effectAllowed = 'move';
        });
        lane.append(block);
      });

      row.append(label, lane);
      els.rows.append(row);
    });

    const gutterWidth = els.scroll.clientWidth < 680 ? 72 : 100;
    els.playhead.style.left = gutterWidth + (state.currentTime / 1000) * state.zoom + 'px';
    $('currentTime').textContent = fmt(state.currentTime);
    $('totalTime').textContent = fmt(state.duration);
    $('timelineDuration').textContent = fmt(state.duration);
    $('zoomLabel').textContent = state.zoom + ' px/s';
    $('splitBtn').disabled = !selectedClip();
    $('deleteClipBtn').disabled = !selectedClip();
  }

  function selectClip(trackId, clipId) {
    const track = state.tracks.find((t) => t.id === trackId);
    const clip = track && track.clips.find((c) => c.id === clipId);
    if (!clip) return;
    state.selected = { trackId, clipId, mediaId: clip.mediaId };
    const m = mediaById(clip.mediaId);
    if (m) showMediaPreview(m);
    state.currentTime = clip.start;
    renderAll();
  }

  function renderInspector() {
    const chosen = selectedClip();
    els.inspector.innerHTML = '';
    if (!chosen) {
      els.inspector.innerHTML = '<div class="empty-state">Select a clip on the timeline to view its properties.</div>';
      return;
    }
    const { track, clip, media } = chosen;

    const group = document.createElement('div');
    group.className = 'property-group';
    const heading = document.createElement('h3');
    heading.textContent = 'Selected clip';
    group.append(heading);

    const name = document.createElement('div');
    name.className = 'field';
    const label = document.createElement('label');
    label.textContent = 'Media';
    const value = document.createElement('input');
    value.value = media ? media.name : '(Missing media — re-import original file)';
    value.readOnly = true;
    name.append(label, value);
    group.append(name);

    const timing = document.createElement('div');
    timing.className = 'property-group';
    const th = document.createElement('h3');
    th.textContent = 'Timing & Audio';
    timing.append(th);

    function numberField(title, val, onChange) {
      const wrap = document.createElement('div');
      wrap.className = 'field';
      const l = document.createElement('label');
      l.textContent = title;
      const input = document.createElement('input');
      input.type = 'number';
      input.min = '0';
      input.step = '0.01';
      input.value = (val / 1000).toFixed(2);
      input.addEventListener('change', () => onChange(Math.round(Number(input.value) * 1000)));
      wrap.append(l, input);
      return wrap;
    }

    const pair = document.createElement('div');
    pair.className = 'field-row';
    pair.append(
      numberField('Source in (s)', clip.in, (v) => {
        if (v >= 0 && v < clip.out) {
          pushUndo();
          clip.in = v;
          renderAll();
        } else {
          toast('Source in must be before source out.');
        }
      }),
      numberField('Source out (s)', clip.out, (v) => {
        const maxDur = media && media.duration ? media.duration : v;
        if (v > clip.in && v <= maxDur) {
          pushUndo();
          clip.out = v;
          renderAll();
        } else {
          toast('Source out must be after source in and within media duration.');
        }
      })
    );
    timing.append(pair);
    timing.append(
      numberField('Timeline start (s)', clip.start, (v) => {
        if (v >= 0) {
          pushUndo();
          clip.start = v;
          renderAll();
        }
      })
    );

    if (track.kind !== 'audio') {
      const fadePair = document.createElement('div');
      fadePair.className = 'field-row';
      const dur = clip.out - clip.in;
      fadePair.append(
        numberField('Fade in (s)', clip.fadeInMs || 0, (v) => {
          if (v >= 0 && v <= dur) {
            pushUndo();
            clip.fadeInMs = v;
            renderAll();
          } else {
            toast('Fade in must fit inside the clip.');
          }
        }),
        numberField('Fade out (s)', clip.fadeOutMs || 0, (v) => {
          if (v >= 0 && v <= dur) {
            pushUndo();
            clip.fadeOutMs = v;
            renderAll();
          } else {
            toast('Fade out must fit inside the clip.');
          }
        })
      );
      timing.append(fadePair);

      const anim = document.createElement('div');
      anim.className = 'field';
      const l = document.createElement('label');
      l.textContent = 'Animation';
      const select = document.createElement('select');
      [
        ['none', 'None'],
        ['zoom-in', 'Zoom in'],
        ['zoom-out', 'Zoom out'],
        ['pan-left', 'Pan left'],
        ['pan-right', 'Pan right'],
        ['rotate', 'Rotate'],
      ].forEach(([v, t]) => {
        const o = document.createElement('option');
        o.value = v;
        o.textContent = t;
        select.append(o);
      });
      select.value = clip.animation || 'none';
      select.addEventListener('change', () => {
        pushUndo();
        clip.animation = select.value;
      });
      anim.append(l, select);
      timing.append(anim);
    }

    const vol = document.createElement('div');
    vol.className = 'field';
    const vl = document.createElement('label');
    vl.textContent = `Clip volume · ${clip.volume.toFixed(2)}×`;
    const slider = document.createElement('input');
    slider.type = 'range';
    slider.min = '0';
    slider.max = '4';
    slider.step = '.05';
    slider.value = clip.volume;
    slider.addEventListener('input', () => {
      clip.volume = Number(slider.value);
      vl.textContent = `Clip volume · ${clip.volume.toFixed(2)}×`;
      if (media && (media.kind === 'video' || media.kind === 'audio')) {
        const player = media.kind === 'video' ? els.video : els.audio;
        player.volume = Math.min(1, Math.max(0, clip.volume));
      }
    });
    vol.append(vl, slider);
    timing.append(vol);

    els.inspector.append(group, timing);
    const note = document.createElement('p');
    note.className = 'property-note';
    note.textContent = 'Trim values are measured in seconds from the original media. Changes are reflected in the project timeline.';
    els.inspector.append(note);
  }

  function renderAll() {
    renderMedia();
    renderTimeline();
    renderInspector();
  }

  function play() {
    const chosen = selectedClip();
    if (!chosen || !chosen.media) {
      toast('Select a timeline clip with loaded media first.');
      return;
    }
    const { clip, media } = chosen;
    const offset = Math.max(0, state.currentTime - clip.start);
    if (media.kind === 'video') {
      els.video.volume = Math.min(1, Math.max(0, clip.volume));
      els.video.currentTime = (clip.in + offset) / 1000;
      els.video.play().catch(() => toast('Playback could not start.'));
    } else if (media.kind === 'audio') {
      els.audio.volume = Math.min(1, Math.max(0, clip.volume));
      els.audio.currentTime = (clip.in + offset) / 1000;
      els.audio.play().catch(() => toast('Playback could not start.'));
    }
    state.playing = true;
    $('playBtn').textContent = 'Ⅱ';
    state.lastTick = performance.now();
    cancelAnimationFrame(state.raf);
    state.raf = requestAnimationFrame(tick);
  }

  function tick(now) {
    if (!state.playing) return;
    const delta = now - state.lastTick;
    state.lastTick = now;
    state.currentTime += delta;
    const chosen = selectedClip();
    if (chosen && chosen.media) {
      const end = chosen.clip.start + chosen.clip.out - chosen.clip.in;
      if (state.currentTime >= end) {
        state.currentTime = end;
        stopPlayback();
      } else if (chosen.media.kind === 'video' || chosen.media.kind === 'audio') {
        const player = chosen.media.kind === 'video' ? els.video : els.audio;
        const expected = (chosen.clip.in + state.currentTime - chosen.clip.start) / 1000;
        if (Math.abs(player.currentTime - expected) > 0.35) player.currentTime = expected;
      }
    } else if (state.currentTime >= state.duration) {
      stopPlayback();
    }
    const gutterWidth = els.scroll.clientWidth < 680 ? 72 : 100;
    els.playhead.style.left = gutterWidth + (state.currentTime / 1000) * state.zoom + 'px';
    $('currentTime').textContent = fmt(state.currentTime);
    if (state.playing) state.raf = requestAnimationFrame(tick);
  }

  function stopPlayback() {
    state.playing = false;
    cancelAnimationFrame(state.raf);
    els.video.pause();
    els.audio.pause();
    $('playBtn').textContent = '▶';
  }

  function splitSelected() {
    const chosen = selectedClip();
    if (!chosen) return;
    const { track, clip } = chosen;
    const sourceTime = clip.in + (state.currentTime - clip.start);
    if (sourceTime <= clip.in || sourceTime >= clip.out) {
      toast('Move the playhead inside the selected clip before splitting.');
      return;
    }
    pushUndo();
    const oldOut = clip.out;
    const right = {
      ...clip,
      id: uid('clip'),
      in: sourceTime,
      out: oldOut,
      start: state.currentTime,
      volume: clip.volume,
    };
    clip.out = sourceTime;
    track.clips.splice(track.clips.indexOf(clip) + 1, 0, right);
    state.selected = { trackId: track.id, clipId: right.id, mediaId: right.mediaId };
    renderAll();
    toast('Clip split at playhead.');
  }

  function removeSelected() {
    const chosen = selectedClip();
    if (!chosen) return;
    pushUndo();
    chosen.track.clips = chosen.track.clips.filter((c) => c.id !== chosen.clip.id);
    state.selected = null;
    stopPlayback();
    renderAll();
  }

  function saveProject() {
    const data = {
      format: 'vecut-web',
      version: 1,
      name: $('projectName').value,
      tracks: state.tracks.map((t) => ({
        id: t.id,
        name: t.name,
        kind: t.kind,
        muted: Boolean(t.muted),
        visible: t.visible !== false,
        clips: t.clips.map((c) => ({ ...c })),
      })),
      media: state.media.map((m) => ({
        id: m.id,
        name: m.name,
        kind: m.kind,
        duration: m.duration,
        size: m.size,
        width: m.width,
        height: m.height,
      })),
    };
    const blob = new Blob([JSON.stringify(data, null, 2)], { type: 'application/json' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `${(data.name || 'vecut-project').replace(/[^a-z0-9-_]+/gi, '-')}.vecut`;
    a.click();
    URL.revokeObjectURL(url);
    toast('Project file saved. Keep the original media files to reopen it.');
  }

  function importDesktopProject(data) {
    const kindMap = ['video', 'audio', 'image'];
    const trackKindMap = ['video', 'audio', 'overlay'];
    $('projectName').value = data.name || 'Untitled Project';
    state.tracks = data.tracks.map((t) => ({
      id: t.id || uid('track'),
      name: t.name || 'Track',
      kind: trackKindMap[t.kind] || 'video',
      muted: Boolean(t.muted),
      visible: t.visible !== false,
      clips: (Array.isArray(t.clips) ? t.clips : []).map((c) => ({
        id: c.id || uid('clip'),
        mediaId: c.mediaId,
        in: Number(c.sourceInMs) || 0,
        out: Number(c.sourceOutMs) || 5000,
        start: Number(c.timelineStartMs) || 0,
        volume: typeof c.volume === 'number' ? c.volume : 1,
        fadeInMs: Number(c.transitionFadeInMs) || 0,
        fadeOutMs: Number(c.transitionFadeOutMs) || 0,
        animation: 'none',
      })),
    }));
    state.media = [];
    state.pendingMedia = (Array.isArray(data.media) ? data.media : []).map((m) => ({
      id: m.id,
      name: m.displayName || m.name || 'media',
      kind: kindMap[m.kind] || 'video',
      duration: Number(m.durationMs) || 0,
    }));
  }

  function openProject(file) {
    const reader = new FileReader();
    reader.onload = () => {
      try {
        const data = JSON.parse(reader.result);
        if (data.format === 'VeCutProject' && data.version === 1 && Array.isArray(data.tracks)) {
          importDesktopProject(data);
        } else if (data.format === 'vecut-web' && Array.isArray(data.tracks) && Array.isArray(data.media)) {
          $('projectName').value = data.name || 'Untitled Project';
          state.tracks = data.tracks.map((t) => ({
            ...t,
            muted: Boolean(t.muted),
            visible: t.visible !== false,
            clips: Array.isArray(t.clips) ? t.clips : [],
          }));
          state.media = [];
          state.pendingMedia = Array.isArray(data.media) ? data.media.slice() : [];
        } else {
          throw new Error('Not a supported VeCut project');
        }
        state.selected = null;
        state.currentTime = 0;
        state.undoStack = [];
        state.redoStack = [];
        updateHistoryButtons();
        renderAll();
        toast('Project opened. Re-import the original media files to reconnect clips.');
      } catch (e) {
        toast('Could not open project: ' + e.message);
      }
    };
    reader.readAsText(file);
  }

  $('importBtn').addEventListener('click', () => $('mediaInput').click());
  $('browseBtn').addEventListener('click', () => $('mediaInput').click());
  els.mediaDrop.addEventListener('click', (e) => {
    if (e.target.tagName !== 'BUTTON') $('mediaInput').click();
  });
  $('mediaInput').addEventListener('change', (e) => {
    importFiles(e.target.files);
    e.target.value = '';
  });
  ['dragenter', 'dragover'].forEach((type) =>
    els.mediaDrop.addEventListener(type, (e) => {
      e.preventDefault();
      els.mediaDrop.classList.add('drag-over');
    })
  );
  ['dragleave', 'drop'].forEach((type) =>
    els.mediaDrop.addEventListener(type, (e) => {
      e.preventDefault();
      els.mediaDrop.classList.remove('drag-over');
    })
  );
  els.mediaDrop.addEventListener('drop', (e) => importFiles(e.dataTransfer.files));

  $('playBtn').addEventListener('click', () => (state.playing ? stopPlayback() : play()));
  $('stopBtn').addEventListener('click', () => {
    stopPlayback();
    state.currentTime = 0;
    renderTimeline();
  });
  $('toStartBtn').addEventListener('click', () => {
    stopPlayback();
    state.currentTime = 0;
    renderTimeline();
  });
  $('splitBtn').addEventListener('click', splitSelected);
  $('deleteClipBtn').addEventListener('click', removeSelected);
  els.undoBtn.addEventListener('click', undo);
  els.redoBtn.addEventListener('click', redo);
  els.snapBtn.addEventListener('click', () => {
    state.snap = !state.snap;
    els.snapBtn.textContent = state.snap ? 'Snap: On' : 'Snap: Off';
    els.snapBtn.classList.toggle('active', state.snap);
    els.snapBtn.setAttribute('aria-pressed', String(state.snap));
  });
  els.filterSelect.addEventListener('change', () => {
    state.filter = els.filterSelect.value;
    applyPreviewFilter();
  });

  $('addVideoTrackBtn').addEventListener('click', () => {
    pushUndo();
    const t = {
      id: uid('video'),
      name: 'Video ' + (state.tracks.filter((x) => x.kind === 'video').length + 1),
      kind: 'video',
      muted: false,
      visible: true,
      clips: [],
    };
    state.tracks.push(t);
    renderAll();
  });
  $('addAudioTrackBtn').addEventListener('click', () => {
    pushUndo();
    const t = {
      id: uid('audio'),
      name: 'Audio ' + (state.tracks.filter((x) => x.kind === 'audio').length + 1),
      kind: 'audio',
      muted: false,
      visible: true,
      clips: [],
    };
    state.tracks.push(t);
    renderAll();
  });
  $('zoomInBtn').addEventListener('click', () => {
    state.zoom = Math.min(240, state.zoom + 10);
    renderTimeline();
  });
  $('zoomOutBtn').addEventListener('click', () => {
    state.zoom = Math.max(30, state.zoom - 10);
    renderTimeline();
  });
  $('saveProjectBtn').addEventListener('click', saveProject);
  $('openProjectBtn').addEventListener('click', () => $('projectFileInput').click());
  $('projectFileInput').addEventListener('change', (e) => {
    if (e.target.files[0]) openProject(e.target.files[0]);
    e.target.value = '';
  });
  $('newProjectBtn').addEventListener('click', () => {
    if (
      (state.media.length || state.tracks.some((t) => t.clips.length)) &&
      !confirm('Start a new project? Unsaved timeline changes will be lost.')
    )
      return;
    state.media.forEach((m) => URL.revokeObjectURL(m.url));
    state.media = [];
    state.pendingMedia = [];
    state.tracks = [
      { id: 'video-1', name: 'Video 1', kind: 'video', muted: false, visible: true, clips: [] },
      { id: 'audio-1', name: 'Audio 1', kind: 'audio', muted: false, visible: true, clips: [] },
    ];
    state.selected = null;
    state.currentTime = 0;
    state.undoStack = [];
    state.redoStack = [];
    updateHistoryButtons();
    $('projectName').value = 'Untitled Project';
    stopPlayback();
    hidePreviews();
    renderAll();
  });

  document.addEventListener('keydown', (e) => {
    const inInput = ['INPUT', 'TEXTAREA', 'SELECT'].includes(document.activeElement.tagName);
    if ((e.ctrlKey || e.metaKey) && !inInput) {
      if (e.key.toLowerCase() === 'z' && !e.shiftKey) {
        e.preventDefault();
        undo();
        return;
      }
      if (e.key.toLowerCase() === 'y' || (e.key.toLowerCase() === 'z' && e.shiftKey)) {
        e.preventDefault();
        redo();
        return;
      }
    }
    if (e.code === 'Space' && !inInput) {
      e.preventDefault();
      state.playing ? stopPlayback() : play();
    }
    if ((e.key === 'Delete' || e.key === 'Backspace') && !inInput) {
      removeSelected();
    }
  });

  els.video.addEventListener('ended', () => {
    if (state.playing) stopPlayback();
  });
  els.audio.addEventListener('ended', () => {
    if (state.playing) stopPlayback();
  });

  updateHistoryButtons();
  renderAll();
})();