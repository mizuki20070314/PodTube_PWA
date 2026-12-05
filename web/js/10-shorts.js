/* Shorts: a vertical pager of full-screen clips that loop (ShortsViewController.swift).  The pager scrolls natively with
   scroll snapping; the one <video> element of a player moves into the item that is on screen.  The Shorts tab is one player.
   A Short opened from another screen gets a player of its own, pushed on that screen's stack with a back arrow
   (PT.router.openShorts).  Only one player plays at a time. */
(function (PT) {
  'use strict';
  var h = PT.h;

  /** A picture taller than this (height / width) is not filled to the screen but keeps its black bars (9:16 is 1.78). */
  var TALL = 1.6;
  /** Session state shared by all the players: the Shorts the viewer marked 低評価, and those that are not 9:16. */
  var disliked = {}, letterboxed = {};
  /** The player that is shown, and so the one that may play (see takeOver). */
  var owner = null;

  /** Only the player that is shown plays: the one that played before is stopped. */
  function takeOver(s) {
    if (owner && owner !== s) owner.onHide();
    owner = s;
  }

  /** Another video is starting (see PT.router.play): the Short stops, so that it is not heard under that player. */
  PT.stopShorts = function () { if (owner) owner.onHide(); };

  function channelOf(m) { return { id: m.channelId, name: m.channelName, avatar: m.channelAvatar, handle: '', subscribers: '' }; }
  function setAct(btn, icon, on) { PT.setIcon(btn, icon, 28); btn.classList.toggle('on', !!on); }

  PT.screens.shorts = function (opts) {
    opts = opts || {};
    var pushed = !!opts.pushed;
    var videos = [], entries = {}, infos = {}, requested = {}, items = [];
    var current = -1, sourced = false, loadingSeq = false, seedStarted = false, gen = 0, pausedByUser = false, active = false, destroyed = false;
    var hls = null, primed = false, timer = 0;

    var video = document.createElement('video');
    video.className = 'short-video';
    video.setAttribute('playsinline', ''); video.setAttribute('webkit-playsinline', '');
    video.setAttribute('preload', 'auto');
    video.loop = true;
    video.muted = false;

    var lazy = PT.lazyLoader(null);
    var list = h('div', { class: 'shorts-pager' });
    var state = PT.stateView();
    state.el.classList.add('dark');
    // the top bar, as in the official app: no title; back only when the player was opened from another screen
    var back = PT.iconButton('arrow_back', 24, 'shorts-back', PT.t('common.back'));
    back.hidden = !pushed;
    back.addEventListener('click', function () { PT.nav.back(); });
    var search = PT.iconButton('search', 24, 'shorts-search', PT.t('common.search'));
    search.addEventListener('click', function () { PT.router.openSearchScreen(); });
    var more = PT.iconButton('more_vert', 24, 'shorts-more', PT.t('common.options'));
    more.addEventListener('click', function () { if (videos[current]) PT.router.showVideoMenu(videos[current]); });
    var el = h('div', { class: 'screen-inner shorts' }, list, state.el, back, search, more);

    // -----------------------------------------------------------------------------------------------------------
    // playback of the active clip
    // -----------------------------------------------------------------------------------------------------------
    var SILENT = 'data:audio/wav;base64,UklGRiQAAABXQVZFZm10IBAAAAABAAEARKwAAIhYAQACABAAZGF0YQAAAAA=';
    function prime() {                                          // inside a user gesture (see player.js)
      if (primed) return;
      primed = true;
      try { video.src = SILENT; var p = video.play(); if (p && p.catch) p.catch(PT.noop); } catch (e) { /* ignore */ }
    }
    function destroyEngine() { if (hls) { try { hls.destroy(); } catch (e) { /* ignore */ } hls = null; } }
    function setSource(info) {
      destroyEngine();
      var url;
      if (info.hls) url = PT.api.base + '/hls/' + info.sid + '/master.m3u8?maxh=0&hl=' + encodeURIComponent(PT.settings.hl());
      else if (info.progressive) url = PT.api.base + '/hls/' + info.sid + '/prog';
      else return false;
      if (info.hls && window.Hls && window.Hls.isSupported() && !PT.isApple) {
        hls = new window.Hls({ enableWorker: true, maxBufferLength: 20, abrEwmaDefaultEstimate: 4000000 });
        hls.loadSource(url);
        hls.attachMedia(video);
      } else { video.src = url; try { video.load(); } catch (e) { /* ignore */ } }
      return true;
    }
    function playShort() {
      var p = video.play();
      if (p && p.catch) p.catch(function () { if (items[current] && video.paused) items[current].setPaused(true); });
    }

    var refused = {};                       // Shorts that YouTube would not hand to the server (HTTP 429 `botcheck`)
    function loadInfo(id) {
      var i = infos[id];
      if (i && Date.now() - i.t < 3600000) return Promise.resolve(i.v);
      return PT.api.play(id).then(function (info) { infos[id] = { v: info, t: Date.now() }; delete refused[id]; return info; }, function (e) {
        if (e && e.code === 'botcheck') refused[id] = true;
        return null;
      });
    }

    function loadDetails(v) {
      if (entries[v.id] || requested[v.id]) return;
      requested[v.id] = true;
      PT.api.reelItem(v.id).then(function (entry) {
        if (destroyed) return;
        entries[v.id] = entry;
        var i = indexOfVideo(v.id);
        if (i < 0) return;
        var m = Object.assign({}, videos[i]);
        ['title', 'channelName', 'channelId', 'channelAvatar'].forEach(function (k) { if (entry.video[k]) m[k] = entry.video[k]; });
        videos[i] = m;
        if (items[i]) items[i].configure(m, entry);
      }, PT.noop);
    }
    function indexOfVideo(id) {
      for (var i = 0; i < videos.length; i++) if (videos[i].id === id) return i;
      return -1;
    }

    function activate(index) {
      if (destroyed || index < 0 || index >= videos.length || index === current) return;
      if (current >= 0 && items[current]) items[current].detach();
      current = index;
      sourced = false;
      var v = videos[index], g = gen;
      pausedByUser = false;
      video.pause();
      var it = items[index];
      it.attach(video);
      it.setFit(!!letterboxed[v.id]);
      it.setLoading(true); it.setPaused(false); it.showPoster(true);
      loadDetails(v);
      loadInfo(v.id).then(function (info) {
        if (g !== gen || current !== index || !info) {
          if (current === index && !info) { it.setLoading(false); it.setNotice(!!refused[v.id], v.id); }
          return;
        }
        it.setNotice(false, v.id);
        if (!setSource(info)) { it.setLoading(false); return; }
        sourced = true;
        if (active && !pausedByUser) playShort();
        waitForFirstFrame(index, g);
      });
      if (index + 1 < videos.length) loadInfo(videos[index + 1].id);               // warm the next one
      if (index >= videos.length - 3 && videos.length) fetchSequence(videos[videos.length - 1].id);
    }

    function waitForFirstFrame(index, g) {
      var tries = 0;
      (function check() {
        if (g !== gen || current !== index) return;
        if (!video.paused && video.currentTime > 0.05 && video.readyState >= 2) {
          items[index].setLoading(false); items[index].showPoster(false);
          return;
        }
        if (tries++ < 60) setTimeout(check, 200);
        else { items[index].setLoading(false); items[index].showPoster(false); }
      })();
    }

    video.addEventListener('timeupdate', function () {
      if (current < 0 || !items[current]) return;
      var d = video.duration;
      if (isFinite(d) && d > 0) items[current].setProgress(video.currentTime / d);
    });
    video.addEventListener('playing', function () { if (current >= 0 && items[current]) { items[current].setLoading(false); items[current].setPaused(false); } });
    video.addEventListener('waiting', function () { if (current >= 0 && items[current] && video.currentTime > 0.1) items[current].setLoading(true); });
    video.addEventListener('canplay', function () { if (current >= 0 && items[current]) items[current].setLoading(false); });
    video.addEventListener('loadedmetadata', function () {
      if (current < 0 || !items[current] || !video.videoWidth || !video.videoHeight) return;
      var id = videos[current].id, tall = video.videoHeight / video.videoWidth < TALL;
      if (tall) letterboxed[id] = true; else delete letterboxed[id];
      items[current].setFit(tall);
    });

    // -----------------------------------------------------------------------------------------------------------
    // items
    // -----------------------------------------------------------------------------------------------------------
    function makeItem(v, index) {
      var poster = PT.mkImg('short-poster');
      lazy.set(poster, PT.thumbUrl(v));
      var pauseIcon = h('div', { class: 'sh-pause', hidden: true, html: PT.iconSvg('play_arrow', 64) });
      var spinner = h('div', { class: 'spinner white sh-spinner', hidden: true });
      var progress = h('div', { class: 'sh-progress' });
      var videoSlot = h('div', { class: 'sh-videoslot' });
      // when YouTube refuses the server's IP the Short cannot play here: say so, and offer YouTube itself (this device's connection)
      var noticeLink = h('a', { class: 'sh-notice-open', target: '_blank', rel: 'noopener' });
      var noticeText = h('div', { class: 'sh-notice-text' });
      var notice = h('div', { class: 'sh-notice', hidden: true }, noticeText, noticeLink);
      // the right-hand column, from the bottom up: the channel's picture, share, comments, dislike, like
      var likeBtn = PT.iconButton('thumb_up_outline', 28, 'sh-disc', PT.t('video.like'));
      var likeLabel = h('div', { class: 'sh-cap' });
      var dislikeBtn = PT.iconButton('thumb_down_outline', 28, 'sh-disc', PT.t('video.dislike'));
      var cmBtn = PT.iconButton('comment_outline', 28, 'sh-disc', PT.t('video.comments'));
      var cmLabel = h('div', { class: 'sh-cap' });
      var shareBtn = PT.iconButton('share_outline', 28, 'sh-disc', PT.t('video.share'));
      var chBtn = h('button', { class: 'sh-chbtn', type: 'button', 'aria-label': PT.t('video.channel') });
      var chImg = PT.mkImg('sh-chimg');
      chBtn.appendChild(chImg);
      var rail = h('div', { class: 'sh-rail' },
        h('div', { class: 'sh-act' }, likeBtn, likeLabel),
        h('div', { class: 'sh-act' }, dislikeBtn, h('div', { class: 'sh-cap', text: PT.t('video.dislike') })),
        h('div', { class: 'sh-act' }, cmBtn, cmLabel),
        h('div', { class: 'sh-act' }, shareBtn, h('div', { class: 'sh-cap', text: PT.t('video.share') })),
        chBtn);
      // bottom left: the channel's row (picture, name, subscribe pill), then the title, two lines at most
      var avatar = PT.mkImg('avatar sh-avatar');
      var chName = h('div', { class: 'sh-channel' });
      var subBtn = h('button', { class: 'sh-sub', type: 'button' });
      var titleEl = h('div', { class: 'sh-title' });
      var bottom = h('div', { class: 'sh-bottom' }, h('div', { class: 'sh-chrow' }, avatar, chName, subBtn), titleEl);
      var card = h('div', { class: 'short-card' }, poster, videoSlot, h('div', { class: 'sh-shade' }), h('div', { class: 'sh-grad' }),
        pauseIcon, notice, rail, bottom, spinner, h('div', { class: 'sh-track' }), progress);
      var root = h('div', { class: 'short' }, card);

      // a liked Short shows its thumb filled; a disliked one its thumb turned down; the two exclude each other
      function refreshState() {
        var m = videos[index];
        var dis = !!m && !!disliked[m.id];
        var liked = !!m && !dis && PT.store.isLiked(m.id);
        setAct(likeBtn, liked ? 'thumb_up' : 'thumb_up_outline', liked);
        setAct(dislikeBtn, dis ? 'thumb_down' : 'thumb_down_outline', dis);
        var cid = m ? m.channelId : '';
        var subbed = !!cid && PT.store.isSubscribed(cid);
        subBtn.hidden = !cid;
        subBtn.classList.toggle('on', subbed);
        subBtn.textContent = subbed ? PT.t('video.subscribed') : PT.t('video.subscribeShort');
      }
      var item = {
        el: root,
        refresh: refreshState,
        configure: function (m, entry) {
          chName.textContent = m.channelName || '';
          titleEl.textContent = m.title || '';
          if (m.channelAvatar) { lazy.set(avatar, m.channelAvatar); lazy.set(chImg, m.channelAvatar); }
          avatar.hidden = !m.channelAvatar;
          chBtn.hidden = !m.channelAvatar;
          likeLabel.textContent = (entry && entry.likes) || '';
          cmLabel.textContent = (entry && entry.comments) || '';
          item.setFit(!!letterboxed[m.id]);
          refreshState();
        },
        attach: function (vid) { videoSlot.appendChild(vid); },
        detach: function () { if (video.parentNode === videoSlot) videoSlot.removeChild(video); progress.style.width = '0'; pauseIcon.hidden = true; spinner.hidden = true; poster.style.visibility = ''; },
        setLoading: function (on) { spinner.hidden = !on; },
        setNotice: function (on, id) {
          notice.hidden = !on;
          if (!on) return;
          noticeText.textContent = PT.t('embed.title');
          noticeLink.textContent = PT.t('embed.openYouTube');
          noticeLink.href = 'https://www.youtube.com/shorts/' + encodeURIComponent(id);
        },
        setPaused: function (p) { pauseIcon.hidden = !p; },
        setProgress: function (f) { progress.style.width = (PT.clamp(f, 0, 1) * 100) + '%'; },
        setFit: function (tall) { card.classList.toggle('letterbox', !!tall); },
        showPoster: function (on) { poster.style.visibility = on ? '' : 'hidden'; }
      };
      item.configure(v, entries[v.id]);

      // a tap on the picture, the controls or the captions does its own job; any other tap plays or pauses the Short
      card.addEventListener('click', function (e) {
        if (e.target.closest && e.target.closest('button, a, .avatar, .sh-channel, .sh-act')) return;
        if (index !== current) return;
        if (!video.paused) { video.pause(); pausedByUser = true; item.setPaused(true); }
        else { pausedByUser = false; playShort(); item.setPaused(false); }
      });
      likeBtn.addEventListener('click', function () {
        var m = videos[index];
        if (!m) return;
        delete disliked[m.id];                              // liking takes a dislike away
        PT.account.toggleLike(m);
        refreshState();
      });
      dislikeBtn.addEventListener('click', function () {
        var m = videos[index];
        if (!m) return;
        var on = !disliked[m.id];
        if (on) disliked[m.id] = true; else delete disliked[m.id];
        PT.account.setLike(m, on ? 'dislike' : 'none');
        refreshState();
      });
      cmBtn.addEventListener('click', function () { if (videos[index]) PT.router.play(videos[index]); });
      shareBtn.addEventListener('click', function () { var m = videos[index]; if (m) PT.share({ title: m.title || '', url: 'https://youtube.com/shorts/' + m.id }); });
      subBtn.addEventListener('click', function () {
        var m = videos[index];
        if (!m || !m.channelId) return;
        PT.account.toggleSubscribe(channelOf(m));
        refreshState();
      });
      var openChannel = function () {
        var m = videos[index], e = entries[m.id];
        PT.router.openChannel((e && e.video.channelId) || m.channelId, m.channelName);
      };
      avatar.addEventListener('click', openChannel);
      chName.addEventListener('click', openChannel);
      chBtn.addEventListener('click', openChannel);
      return item;
    }

    /** The labels and states of the items follow the store (likes, subscriptions). */
    function onStore() { items.forEach(function (it) { if (it.refresh) it.refresh(); }); }
    PT.on('store', onStore);
    PT.on('settings', onStore);

    function render(startIndex) {
      gen++;
      destroyEngine();
      current = -1;
      sourced = false;
      PT.clear(list);
      items = videos.map(function (v, i) { var it = makeItem(v, i); list.appendChild(it.el); return it; });
      state.hide();
      if (!videos.length) return;
      var idx = PT.clamp(startIndex || 0, 0, videos.length - 1);
      requestAnimationFrame(function () {
        if (destroyed) return;
        list.scrollTop = idx * list.clientHeight;
        activate(idx);
      });
    }

    function appendVideos(fresh) {
      var start = videos.length;
      fresh.forEach(function (v, k) { videos.push(v); var it = makeItem(v, start + k); items.push(it); list.appendChild(it.el); });
    }

    list.addEventListener('scroll', function () {
      clearTimeout(timer);
      timer = setTimeout(function () {
        var hgt = Math.max(1, list.clientHeight);
        activate(Math.round(list.scrollTop / hgt));
      }, 110);
    }, { passive: true });

    // -----------------------------------------------------------------------------------------------------------
    // data
    // -----------------------------------------------------------------------------------------------------------
    function showError(text) {
      seedStarted = false;
      state.show('cloud_off', PT.t('common.error'), text, PT.t('common.retry'));
    }
    state.onAction = function () { seedStarted = false; seedFromHome(); };

    /** Any video id works as a seed for YouTube's Shorts sequence, so the first home-feed video is used. */
    function seedFromHome() {
      if (seedStarted) return;
      seedStarted = true;
      state.loading();
      PT.api.post('home', { seen: [], fresh: false }).then(function (page) {
        if (destroyed) return;
        var all = [];
        (page.items || []).forEach(function (it) { if (it.type === 'video') all.push(it.video); else if (it.type === 'shorts') all = all.concat(it.videos); });
        var shorts = all.filter(function (v) { return v.isShort; });
        if (shorts.length) { videos = shorts; render(0); }
        var seed = shorts.length ? shorts[shorts.length - 1].id : (all[0] && all[0].id);
        if (seed) fetchSequence(seed);
        else if (!shorts.length) showError('');
      }, function (e) { if (!destroyed) showError(e && e.message); });
    }

    function fetchSequence(seed) {
      if (loadingSeq) return;
      loadingSeq = true;
      PT.api.reelSeq(seed).then(function (ids) {
        loadingSeq = false;
        if (destroyed) return;
        var known = {};
        videos.forEach(function (v) { known[v.id] = true; });
        var fresh = ids.filter(function (id) { return !known[id]; }).map(function (id) { return { id: id, title: '', channelName: '', channelId: '', channelAvatar: '', thumbnail: '', duration: '', views: '', published: '', isLive: false, isUpcoming: false, isShort: true }; });
        if (!videos.length) { videos = fresh; render(0); }
        else if (fresh.length) appendVideos(fresh);
        if (!videos.length) showError('');
      }, function (e) { loadingSeq = false; if (!destroyed && !videos.length) showError(e && e.message); });
    }

    function onVisibility() { if (document.hidden) video.pause(); }
    document.addEventListener('visibilitychange', onVisibility);

    var screen = {
      el: el,
      prime: prime,
      scrollToTop: function (smooth) {
        if (videos.length) { try { list.scrollTo({ top: 0, behavior: smooth ? 'smooth' : 'auto' }); } catch (e) { list.scrollTop = 0; } }
      },
      onShow: function () {
        active = true;
        takeOver(screen);
        prime();
        PT.player.pause();
        if (!videos.length) seedFromHome();
        else if (!pausedByUser && current >= 0 && sourced) playShort();     // (a clip still loading starts when it is ready)
      },
      onHide: function () { active = false; video.pause(); if (owner === screen) owner = null; },
      open: function (list2, startIndex) {
        seedStarted = true;
        videos = list2.slice();
        render(startIndex);
        if (list2.length) fetchSequence(list2[list2.length - 1].id);
      },
      /** A pushed player is popped: its clip stops, and its listeners and media go. */
      destroy: function () {
        destroyed = true;
        gen++;
        clearTimeout(timer);
        video.pause();
        destroyEngine();
        if (owner === screen) owner = null;
        PT.remove(video);
        video.removeAttribute('src');
        try { video.load(); } catch (e) { /* ignore */ }
        document.removeEventListener('visibilitychange', onVisibility);
        PT.off('store', onStore);
        PT.off('settings', onStore);
        lazy.disconnect();
        items = [];
        videos = [];
      }
    };
    if (!pushed) PT.shortsScreen = screen;
    return screen;
  };
})(window.PT);
