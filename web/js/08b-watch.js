/* The "now playing" surface: player, details, related videos, comments and their replies, the live chat, mini player
   (WatchViewController.swift, WatchHeader.swift, Comments.swift, LiveChatPanel.swift, LiveChat.swift). */
(function (PT) {
  'use strict';
  var h = PT.h;
  var MINI_H = 56;
  var MINI_VIDEO_W = Math.round(MINI_H * 16 / 9);

  // ---------------------------------------------------------------------------------------------------------------
  // the details above the related list: title, description, actions, channel, comment teaser, "up next"
  // ---------------------------------------------------------------------------------------------------------------
  function Header() {
    var self = this;
    this.video = null; this.info = null; this.channel = null;
    this.expanded = false; this.disliked = false; this.hasComments = false; this.previewComment = null;
    this.commentCount = ''; this.live = null; this.previewAvatar = null;     // live: the chat session while the stream is on air
    this.onChannel = this.onOpenComments = this.onSeek = null;

    this.titleEl = h('div', { class: 'wh-title' });
    this.metaEl = h('span', { class: 'wh-meta' });
    this.moreEl = h('span', { class: 'wh-more', text: PT.t('common.more') });
    this.desc = h('div', { class: 'wh-desc', hidden: true });
    this.metaRow = h('div', { class: 'wh-metarow' }, this.metaEl, this.moreEl);
    var toggle = function () { self.toggleExpanded(); };
    this.titleEl.addEventListener('click', toggle);
    this.metaRow.addEventListener('click', toggle);

    // like / dislike pill
    this.likeIcon = h('span', { class: 'lk-ico' });
    this.likeLabel = h('span', { class: 'lk-label', text: PT.t('video.like') });
    this.dislikeIcon = h('span', { class: 'lk-ico' });
    var likeBtn = h('button', { class: 'lk-btn like', type: 'button' }, this.likeIcon, this.likeLabel);
    var dislikeBtn = h('button', { class: 'lk-btn dislike', type: 'button', 'aria-label': PT.t('video.dislike') }, this.dislikeIcon);
    this.likePill = h('div', { class: 'likepill' }, likeBtn, h('span', { class: 'lk-div' }), dislikeBtn);
    likeBtn.addEventListener('click', function () { self.likeTapped(); });
    dislikeBtn.addEventListener('click', function () { self.dislikeTapped(); });
    this.shareBtn = PT.pill('share_outline', PT.t('video.share'), 'p-share');
    this.saveBtn = PT.pill('playlist_add', PT.t('video.save'), 'p-save');
    this.downloadBtn = PT.pill('file_download', PT.t('video.download'), 'p-download');
    this.shareBtn.addEventListener('click', function () { if (self.video) PT.router.share(self.video); });
    this.saveBtn.addEventListener('click', function () { if (self.video) PT.router.showPlaylistPicker(self.video); });
    this.downloadBtn.addEventListener('click', function () { self.downloadTapped(); });
    this.actions = h('div', { class: 'wh-actions' }, this.likePill, this.shareBtn, this.downloadBtn, this.saveBtn);

    // channel row
    this.avatar = PT.mkImg('avatar');
    this.chName = h('div', { class: 'whc-name' });
    this.chSubs = h('div', { class: 'whc-subs' });
    this.subBtn = PT.subscribeButton(function () { return self.channel; });
    this.chRow = h('div', { class: 'wh-channel', hidden: true }, this.avatar, h('div', { class: 'whc-txt' }, this.chName, this.chSubs), this.subBtn);
    this.chRow.addEventListener('click', function (e) {
      if (e.target.closest && e.target.closest('.subbtn')) return;
      if (self.video && self.video.channelId && self.onChannel) self.onChannel();
    });

    // comments teaser
    this.cmTitle = h('span', { class: 'cm-title', text: PT.t('video.comments') });
    this.cmCount = h('span', { class: 'cm-count' });
    this.cmAvatar = PT.mkImg('avatar small');
    this.cmText = h('div', { class: 'cm-text' });
    this.cmPreview = h('div', { class: 'cm-preview', hidden: true }, this.cmAvatar, this.cmText);
    this.cmCard = h('button', { class: 'wh-comments', type: 'button', hidden: true },
      h('div', { class: 'cm-head' }, this.cmTitle, this.cmCount, h('span', { class: 'cm-chev', html: PT.iconSvg('chevron_right', 22) })), this.cmPreview);
    this.cmCard.addEventListener('click', function () { if (self.onOpenComments) self.onOpenComments(); });
    this.lazy = PT.lazyLoader(null);

    // "up next" + the autoplay switch
    this.upNext = PT.upNextRow();

    this.el = h('div', { class: 'wh' }, this.titleEl, this.metaRow, this.desc, this.actions, h('div', { class: 'wh-divider' }),
      this.chRow, this.cmCard, this.upNext.el);
    PT.on('store', function () { self.refreshActions(); });
    PT.on('downloads', function () { self.refreshActions(); });
    PT.on('theme', function () { if (self.expanded) self.renderDescription(); });
    PT.on('settings', function () { self.refreshStatic(); });
    PT.on('liveChat', function (s) { if (s === self.live) self.renderCard(); });
  }

  Header.prototype = {
    refreshStatic: function () {
      this.moreEl.textContent = this.expanded ? PT.t('common.less') : PT.t('common.more');
      PT.setPill(this.shareBtn, 'share_outline', PT.t('video.share'));
      this.renderCard();
      this.refreshActions();
    },

    /** Quick pass with the data that is already known from the list item. */
    configurePreview: function (v) {
      this.video = v; this.info = null; this.expanded = false; this.disliked = false; this.hasComments = false; this.previewComment = null;
      this.channel = v.channelId ? { id: v.channelId, name: v.channelName, avatar: v.channelAvatar, handle: '', subscribers: '' } : null;
      this.titleEl.textContent = v.title || '';
      this.titleEl.classList.remove('open');
      this.metaEl.textContent = [v.views, v.published].filter(Boolean).join(' · ');
      this.desc.hidden = true; this.desc.textContent = '';
      this.moreEl.textContent = PT.t('common.more');
      this.moreEl.hidden = false;
      this.applyChannel();
      this.refreshActions(null);
      this.live = null; this.commentCount = '';
      this.renderCard();
      this.el.scrollTop = 0;
    },

    configureInfo: function (i) {
      this.info = i;
      if (this.video && i.title) this.video = Object.assign({}, this.video, { title: i.title });
      this.titleEl.textContent = i.title || (this.video && this.video.title) || '';
      this.updateMeta();
      if (i.channel) {
        this.channel = i.channel;
        if (this.video) this.video = Object.assign({}, this.video, { channelId: i.channel.id, channelName: i.channel.name, channelAvatar: i.channel.avatar });
      }
      this.hasComments = !!i.commentsToken;
      this.commentCount = i.commentCount || '';
      this.renderCard();
      this.applyChannel();
      this.refreshActions(i.likeText);
      if (this.expanded) this.renderDescription();
    },

    updateMeta: function () {
      var i = this.info;
      if (!i) return;
      var views = this.expanded ? i.views : (i.viewsShort || i.views);
      this.metaEl.textContent = [views, i.date].filter(Boolean).join(' · ');
    },

    configureComment: function (c) {
      this.previewComment = c;
      this.renderCard();
    },

    /** The card under the actions. Without a live chat: the comments (title, count, the first comment). While the stream on
     *  screen is on air (`live`): the chat (title, the viewers as the count, the latest message or what the chat says). */
    renderCard: function () {
      var s = this.live;
      if (s) {
        var m = s.messages.length ? s.messages[s.messages.length - 1] : null;
        this.cmTitle.textContent = PT.t('livechat.entry');
        this.cmCount.textContent = (this.info && this.info.views) || '';
        this.cmCard.hidden = false;
        this.cmPreview.hidden = false;
        this.setPreview(m ? m.avatar : null, m ? m.author + ': ' + chatPlain(m) : (s.statusText() || ''), !!m);
        return;
      }
      var c = this.previewComment;
      this.cmTitle.textContent = PT.t('video.comments');
      this.cmCount.textContent = this.commentCount || '';
      this.cmCard.hidden = !this.hasComments;
      this.cmPreview.hidden = !c;
      this.setPreview(c ? c.avatar : null, c ? c.text : '', !!c);
    },

    /** The picture and the text of the card's preview. The picture is set once per URL: it must not blink on every poll. */
    setPreview: function (avatar, text, withAvatar) {
      if (avatar !== this.previewAvatar) { this.previewAvatar = avatar; this.lazy.set(this.cmAvatar, avatar); }
      this.cmAvatar.hidden = !withAvatar;
      this.cmText.textContent = text;
    },

    /** The live chat of the stream on screen (null once it is off air): the card then shows the chat. */
    setLive: function (session) {
      this.live = session || null;
      this.renderCard();
    },

    applyChannel: function () {
      var c = this.channel;
      if (!c) { this.chRow.hidden = true; return; }
      this.chRow.hidden = false;
      this.chName.textContent = c.name || '';
      this.chSubs.textContent = c.subscribers || '';
      this.lazy.set(this.avatar, c.avatar);
      if (this.subBtn._refresh) this.subBtn._refresh();
    },

    refreshActions: function (likeText) {
      var v = this.video;
      if (!v) return;
      var liked = PT.store.isLiked(v.id);
      PT.setIcon(this.likeIcon, liked ? 'thumb_up' : 'thumb_up_outline', 20);
      PT.setIcon(this.dislikeIcon, this.disliked ? 'thumb_down' : 'thumb_down_outline', 20);
      if (typeof likeText === 'string') this.likeLabel.textContent = likeText || PT.t('video.like');
      PT.setPill(this.saveBtn, PT.store.isWatchLater(v.id) ? 'bookmark' : 'playlist_add', PT.t('video.save'));
      var dm = PT.downloads;
      this.downloadBtn.hidden = !(dm && dm.supported);
      if (dm && dm.supported) {
        if (dm.record(v.id)) PT.setPill(this.downloadBtn, 'offline_pin', PT.t('downloads.saved'));
        else if (dm.isDownloading(v.id)) PT.setPill(this.downloadBtn, 'file_download', Math.floor((dm.fraction(v.id) || 0) * 100) + '%');
        else PT.setPill(this.downloadBtn, 'file_download', PT.t('video.download'));
      }
      PT.setPill(this.shareBtn, 'share_outline', PT.t('video.share'));
    },

    expandDescription: function () { if (!this.expanded) this.toggleExpanded(); },
    toggleExpanded: function () {
      this.expanded = !this.expanded;
      this.updateMeta();
      this.moreEl.textContent = this.expanded ? PT.t('common.less') : PT.t('common.more');
      this.desc.hidden = !this.expanded;
      this.titleEl.classList.toggle('open', this.expanded);
      if (this.expanded) this.renderDescription();
    },

    renderDescription: function () {
      var text = (this.info && this.info.description) || '';
      PT.clear(this.desc);
      var self = this;
      this.desc.appendChild(PT.linkify(text, {
        seek: function (s) { PT.player.seek(s); },
        search: function (q) { PT.router.openSearch(q); }
      }));
    },

    likeTapped: function () {
      var v = this.video;
      if (!v) return;
      var was = PT.store.isLiked(v.id);
      this.disliked = false;
      PT.account.setLike(v, was ? 'none' : 'like');
      if (!was) PT.toast(PT.t('library.liked'));
      this.refreshActions();
    },
    dislikeTapped: function () {
      var v = this.video;
      if (!v) return;
      this.disliked = !this.disliked;
      if (PT.account.isSignedIn) PT.account.setLike(v, this.disliked ? 'dislike' : 'none');
      else if (this.disliked && PT.store.isLiked(v.id)) PT.store.toggleLike(v);
      this.refreshActions();
    },

    /** What the signed-in account says about this video: exact like / dislike and subscription state. */
    applyAccount: function (s) {
      var v = this.video;
      if (!v || !s) return;
      if (s.likeStatus) {
        this.disliked = s.likeStatus === 'DISLIKE';
        PT.store.setLiked(v, s.likeStatus === 'LIKE');
      }
      var c = this.channel;
      if (c && s.subscribed !== null && s.subscribed !== undefined && (!s.channelId || s.channelId === c.id)) {
        if (s.subscribed) PT.store.subscribe(c); else PT.store.unsubscribe(c.id);
      }
      this.refreshActions();
      if (this.subBtn._refresh) this.subBtn._refresh();
    },

    downloadTapped: function () {
      var v = this.video, dm = PT.downloads;
      if (!v || !dm) return;
      if (dm.record(v.id)) {
        PT.sheet.show({ title: PT.t('video.download'), actions: [{ title: PT.t('common.delete'), icon: 'delete', destructive: true, handler: function () { dm.remove(v.id); } }] });
      } else if (dm.isDownloading(v.id)) {
        PT.sheet.show({ title: PT.t('video.download'), actions: [{ title: PT.t('common.cancel'), icon: 'close', destructive: true, handler: function () { dm.cancel(v.id); } }] });
      } else PT.router.startDownload(v);
    }
  };

  /** "Up next" with the autoplay switch */
  PT.upNextRow = function () {
    var sw = h('button', { class: 'switch', type: 'button', role: 'switch' }, h('i'));
    var el = h('div', { class: 'upnext' }, h('div', { class: 'un-title', text: PT.t('video.nextUp') }),
      h('span', { class: 'un-label', text: PT.t('video.autoplay') }), sw);
    function refresh() { sw.classList.toggle('on', PT.settings.autoplay); sw.setAttribute('aria-checked', PT.settings.autoplay ? 'true' : 'false'); }
    sw.addEventListener('click', function () { PT.settings.autoplay = !PT.settings.autoplay; PT.emit('autoplay'); });
    PT.on('autoplay', refresh); PT.on('settings', function () { el.firstChild.textContent = PT.t('video.nextUp'); el.childNodes[1].textContent = PT.t('video.autoplay'); });
    refresh();
    return { el: el };
  };

  // ---------------------------------------------------------------------------------------------------------------
  // comments panel (slides over the related list)
  // ---------------------------------------------------------------------------------------------------------------
  function CommentsPanel(token, sortTokens, countText, firstPage, onClose) {
    var self = this;
    this.firstToken = token; this.sortTokens = sortTokens || []; this.currentSort = 0;
    this.comments = []; this.continuation = null; this.loading = false; this.gen = 0;
    this.replies = null; this.repliesHist = null;          // the replies of one comment, open over this panel
    this.title = h('span', { class: 'cp-title', text: PT.t('comments.title') });
    this.count = h('span', { class: 'cp-count', text: countText || '' });
    this.sortBtn = PT.iconButton('swap_vert', 22, 'cp-sort', 'sort');
    this.sortBtn.hidden = this.sortTokens.length < 2;
    this.closeBtn = PT.iconButton('close', 22, 'cp-close', PT.t('common.close'));
    this.list = h('div', { class: 'cp-list' });
    this.sentinel = h('div', { class: 'feed-sentinel' });
    this.state = PT.stateView();
    this.scroller = h('div', { class: 'scroll cp-scroll' }, this.list, this.sentinel);
    this.lazy = PT.lazyLoader(null);
    this.el = h('div', { class: 'cpanel' }, h('div', { class: 'cp-bar' }, this.title, this.count, h('span', { class: 'grow' }), this.sortBtn, this.closeBtn),
      this.scroller, this.state.el);
    this.closeBtn.addEventListener('click', onClose);
    this.sortBtn.addEventListener('click', function () {
      PT.sheet.show({ actions: self.sortTokens.map(function (s, i) {
        return { title: s.title, checked: i === self.currentSort, handler: function () {
          self.currentSort = i; self.comments = []; self.continuation = null; PT.clear(self.list); self.fetch(s.token);
        } };
      }) });
    });
    this.state.onAction = function () { self.loadFirst(); };
    if ('IntersectionObserver' in window) {
      this.io = new IntersectionObserver(function (es) { if (es[0].isIntersecting && self.continuation) self.fetch(self.continuation); },
        { root: null, rootMargin: '400px 0px' });
      this.io.observe(this.sentinel);
    } else {
      // iOS 12.0 / 12.1 have no IntersectionObserver: watch the scroll position instead
      this.scroller.addEventListener('scroll', PT.debounce(function () {
        var s = self.scroller;
        if (self.continuation && s.scrollHeight - s.scrollTop - s.clientHeight < 600) self.fetch(self.continuation);
      }, 100));
    }
    if (firstPage && firstPage.comments && firstPage.comments.length) {
      this.add(firstPage.comments);
      this.continuation = firstPage.continuation;
      this.updateSentinel();
    } else this.loadFirst();
  }
  CommentsPanel.prototype = {
    destroy: function () { if (this.io) this.io.disconnect(); this.lazy.disconnect(); this.gen++; },

    /** The replies of a comment slide over this panel (the comments keep their scroll position). Back closes them first: the
     *  browser's back button too, through the history entry that is pushed for them. */
    openReplies: function (c) {
      var self = this;
      if (this.replies || !c.repliesToken) return;
      this.replies = new RepliesView(c, function () { self.closeReplies(false); });
      this.el.appendChild(this.replies.el);
      this.repliesHist = PT.hist.push(function () { self.repliesHist = null; self.closeReplies(true); });
    },
    closeReplies: function (fromHistory) {
      var v = this.replies;
      if (!v) return;
      this.replies = null;
      v.destroy();
      PT.remove(v.el);
      var e = this.repliesHist;
      this.repliesHist = null;
      if (e && !fromHistory) PT.hist.release(e);
    },
    updateSentinel: function () {
      PT.clear(this.sentinel);
      if (this.continuation) this.sentinel.appendChild(h('div', { class: 'spinner' }));
    },
    loadFirst: function () {
      this.comments = []; this.continuation = null; PT.clear(this.list);
      this.fetch(this.firstToken);
    },
    add: function (list) {
      var self = this, frag = document.createDocumentFragment();
      list.forEach(function (c) {
        self.comments.push(c);
        frag.appendChild(commentEl(c, 'comment', self.lazy, function (cm) { self.openReplies(cm); }));
      });
      this.list.appendChild(frag);
    },
    fetch: function (token) {
      var self = this;
      if (this.loading) return;
      this.loading = true;
      var g = ++this.gen;
      if (!this.comments.length) this.state.loading();
      PT.api.comments(token).then(function (page) {
        if (g !== self.gen) return;
        self.loading = false;
        self.add(page.comments || []);
        self.continuation = page.continuation;
        self.updateSentinel();
        if (!self.comments.length) self.state.show('info', PT.t('comments.empty')); else self.state.hide();
      }, function (e) {
        if (g !== self.gen) return;
        self.loading = false;
        self.continuation = null;
        self.updateSentinel();
        if (!self.comments.length) self.state.show('cloud_off', PT.t('common.error'), e && e.message, PT.t('common.retry'));
      });
    }
  };

  // ---------------------------------------------------------------------------------------------------------------
  // one comment: a row of the comments panel, or of the replies
  // ---------------------------------------------------------------------------------------------------------------
  /** kind: 'comment' (top level: it has the button to its replies when it has some), 'parent' (the comment whose replies are open,
   *  on a tinted background) or 'reply' (indented, with a smaller picture). */
  function commentEl(c, kind, lazy, onReplies) {
    var av = PT.mkImg('avatar');
    lazy.set(av, c.avatar);
    var body = h('div', { class: 'cm-body' });
    body.appendChild(PT.linkify(c.text, { seek: function (s) { PT.player.seek(s); }, search: function (q) { PT.router.openSearch(q); } }));
    var main = h('div', { class: 'cm-main' },
      h('div', { class: 'cm-name' + (c.isOwner ? ' owner' : ''), text: c.author + (c.published ? ' · ' + c.published : '') }), body,
      h('div', { class: 'cm-foot' }, h('span', { class: 'cm-like', html: PT.iconSvg('thumb_up_outline', 16) }), h('span', { text: c.likes })));
    if (kind === 'comment' && onReplies && c.replyCount > 0 && c.repliesToken) {
      main.appendChild(h('button', { class: 'cm-rbtn', type: 'button', on: { click: function () { onReplies(c); } } },
        h('span', { class: 'cm-rbtn-txt', text: PT.t('comments.replies', String(c.replyCount)) }),
        h('span', { class: 'cm-rbtn-chev', html: PT.iconSvg('expand_more', 16) })));
    }
    return h('div', { class: 'comment' + (kind === 'comment' ? '' : ' ' + kind) }, av, main);
  }

  /** The replies of one comment, over the comments panel: the comment on top (on a tinted background), then its replies. Each page
   *  is asked for when the list nears its end; a page that fails shows a row that asks again. The replies of the first page are asked
   *  with the comment's own token, the next ones with the continuation of the page before. */
  function RepliesView(thread, onBack) {
    var self = this;
    this.nextToken = thread.repliesToken || null;
    this.first = true;
    this.count = 0;
    this.loading = false; this.failed = false; this.closed = false;
    this.lazy = PT.lazyLoader(null);
    this.backBtn = PT.iconButton('arrow_back', 22, 'rp-back', PT.t('common.back'));
    this.backBtn.addEventListener('click', function () { if (onBack) onBack(); });
    this.list = h('div', { class: 'rp-list' }, commentEl(thread, 'parent', this.lazy, null));
    this.foot = h('div', { class: 'rp-foot' });
    this.sentinel = h('div', { class: 'feed-sentinel' });
    this.scroller = h('div', { class: 'scroll rp-scroll' }, this.list, this.foot, this.sentinel);
    this.el = h('div', { class: 'rpanel' },
      h('div', { class: 'rp-bar' }, this.backBtn, h('span', { class: 'rp-title', text: PT.t('comments.repliesTitle') })),
      h('div', { class: 'rp-body' }, this.scroller));
    if ('IntersectionObserver' in window) {
      this.io = new IntersectionObserver(function (es) { if (es[0].isIntersecting) self.checkMore(); }, { root: this.scroller, rootMargin: '400px 0px' });
      this.io.observe(this.sentinel);
    } else {
      // iOS 12.0 / 12.1 have no IntersectionObserver: watch the scroll position instead
      this.scroller.addEventListener('scroll', PT.debounce(function () { self.checkMore(); }, 100));
    }
    this.fetch();
  }
  RepliesView.prototype = {
    destroy: function () { this.closed = true; if (this.io) this.io.disconnect(); this.lazy.disconnect(); },

    /** Near the end of the list: the next page. */
    checkMore: function () {
      var sc = this.scroller;
      if (!this.nextToken || this.loading || this.failed || this.closed) return;
      if (sc.scrollHeight - sc.scrollTop - sc.clientHeight < 400) this.fetch();
    },

    fetch: function () {
      var self = this, token = this.nextToken, first = this.first;
      if (this.loading || this.closed || !token) return;
      this.loading = true; this.failed = false;
      this.renderFoot();
      PT.api.replies(token, first).then(function (page) {
        if (self.closed) return;
        var list = (page && page.comments) || [], frag = document.createDocumentFragment();
        self.loading = false; self.first = false;
        list.forEach(function (c) { self.count++; frag.appendChild(commentEl(c, 'reply', self.lazy, null)); });
        self.list.appendChild(frag);
        // a page that brings nothing and hands back the same token would be asked for again and again
        var more = page && page.continuation;
        self.nextToken = more && !(!list.length && more === token) ? more : null;
        self.renderFoot();
        self.checkMore();
      }, function () {
        if (self.closed) return;
        self.loading = false; self.failed = true;
        self.renderFoot();
      });
    },

    /** The row after the replies: a spinner while a page comes, the retry row when one failed, "no replies" when there are none. */
    renderFoot: function () {
      var self = this;
      PT.clear(this.foot);
      if (this.failed) {
        this.foot.appendChild(h('button', { class: 'rp-retry', type: 'button', text: PT.t('comments.loadFailed'),
          on: { click: function () { self.fetch(); } } }));
      } else if (this.loading || this.nextToken) this.foot.appendChild(PT.spinnerRow());
      else if (!this.count) this.foot.appendChild(h('div', { class: 'rp-none', text: PT.t('comments.noReplies') }));
    }
  };

  // ---------------------------------------------------------------------------------------------------------------
  // live chat (LiveChat.swift, LiveChatPanel.swift): the chat of the stream on screen, read while the watch page shows it.
  // The session reads the tokens, then polls one message batch after another; the card shows the latest message, the chat panel
  // lists the messages kept here.
  // ---------------------------------------------------------------------------------------------------------------
  var CHAT_KEEP = 250;             // the most messages kept (the oldest go first)
  var CHAT_MAX_FAILURES = 3;       // failed requests in a row before the chat waits for a retry
  var HEX_RE = /^#[0-9a-fA-F]{6}$/;

  function hexColor(v) { return typeof v === 'string' && HEX_RE.test(v) ? v : null; }

  /** Black or white, whichever reads better on the colour: 0.299r + 0.587g + 0.114b above 0.6 is light (as LiveChatCell does). */
  function textOn(hex) {
    var r = parseInt(hex.substr(1, 2), 16) / 255, g = parseInt(hex.substr(3, 2), 16) / 255, b = parseInt(hex.substr(5, 2), 16) / 255;
    return 0.299 * r + 0.587 * g + 0.114 * b > 0.6 ? '#0f0f0f' : '#ffffff';
  }

  /** The text of a message as one line (a channel emoji by its shortcut). */
  function chatPlain(m) {
    var out = '';
    if (m.runs && m.runs.length) m.runs.forEach(function (r) { out += (r.emoji !== undefined && r.emoji !== null) ? r.emoji : (r.text || ''); });
    else out = m.text || '';
    if (!out && m.kind === 'superSticker') out = PT.t('livechat.sticker');
    return out;
  }

  /** The badge of the highest role: owner, then moderator, then member. Other viewers have none. */
  function badgeOf(m) {
    if (m.isOwner) return { text: PT.t('livechat.badge.owner'), cls: 'owner' };
    if (m.isModerator) return { text: PT.t('livechat.badge.moderator'), cls: 'moderator' };
    if (m.isMember) return { text: PT.t('livechat.badge.member'), cls: 'member' };
    return null;
  }

  /** The text of a message: plain runs, and channel emoji as their picture (their shortcut when the picture fails). */
  function messageBody(m, lazy) {
    var box = h('div', { class: 'lc-text' });
    var runs = m.runs && m.runs.length ? m.runs : (m.text ? [{ text: m.text }] : []);
    runs.forEach(function (r) {
      if (r.emoji === undefined || r.emoji === null) { if (r.text) box.appendChild(document.createTextNode(r.text)); return; }
      if (!r.image) { box.appendChild(document.createTextNode(r.emoji)); return; }
      var img = PT.mkImg('lc-emoji');
      // no alt text while there is no picture: an <img> without one would show its alt text inside its box and make the line tall
      img.addEventListener('load', function () { img.alt = r.emoji; });
      img.addEventListener('error', function () { if (img.parentNode) img.parentNode.replaceChild(document.createTextNode(r.emoji), img); });
      lazy.set(img, r.image);
      box.appendChild(img);
    });
    if (!box.firstChild && m.kind === 'superSticker') box.appendChild(document.createTextNode(PT.t('livechat.sticker')));
    return box;
  }

  /** The chat of one live stream. Polls are sooner while the chat panel is open, and back off after failures (see `delay`). */
  function LiveChat(videoId) {
    this.videoId = videoId;
    this.mode = 'top';                // 'top' | 'all'
    this.messages = [];
    this.state = 'loading';           // loading | live | ended | unavailable | failed
    this.panelOpen = false;
    this.tokens = null;               // {top, all}
    this.token = null;                // the token of the next poll
    this.serverMs = null;             // the wait that the last poll asked for
    this.failures = 0;
    this.needsTokens = true;          // the tokens are read again before the next poll (after a failure)
    this.started = false; this.stopped = false; this.paused = false; this.busy = false;
    this.gen = 0;                     // answers to requests of an older generation are dropped
    this.timer = 0;
    this.onVis = null;
  }
  LiveChat.prototype = {
    start: function () {
      var self = this;
      if (this.started) return;
      this.started = true;
      this.onVis = function () { self.visibility(); };
      document.addEventListener('visibilitychange', this.onVis);
      if (document.hidden) { this.paused = true; return; }
      this.fetchTokens();
    },

    /** The chat ends: no more requests, and the answers still on their way are dropped. */
    stop: function () {
      this.stopped = true; this.gen++; this.busy = false;
      clearTimeout(this.timer); this.timer = 0;
      if (this.onVis) document.removeEventListener('visibilitychange', this.onVis);
    },

    setPanelOpen: function (on) {
      on = !!on;
      if (this.panelOpen === on) return;
      this.panelOpen = on;
      if (this.timer) this.schedule(this.delay());        // a wait on its way is measured again with the new interval
    },

    /** Top chat or Live chat: the messages are read again in the other mode. */
    setMode: function (m) {
      if (m === this.mode || this.state === 'unavailable' || this.stopped) return;
      this.mode = m;
      this.messages = [];
      this.state = 'loading';
      this.failures = 0;
      this.gen++; this.busy = false;
      clearTimeout(this.timer); this.timer = 0;
      var t = this.tokens && this.tokens[m];
      if (t) { this.token = t; this.needsTokens = false; this.poll(); }
      else { this.needsTokens = true; this.fetchTokens(); }
      this.changed();
    },

    /** Asks again after the chat failed (the row of the list, or the button of the panel). */
    retry: function () {
      if (this.state !== 'failed' || this.stopped) return;
      this.failures = 0; this.state = 'loading';
      this.gen++; this.busy = false;
      clearTimeout(this.timer); this.timer = 0;
      this.fetchTokens();
      this.changed();
    },

    /** What the chat says while it has no message to show (null when it has some). */
    statusText: function () {
      switch (this.state) {
        case 'loading': return PT.t('livechat.loading');
        case 'unavailable': return PT.t('livechat.unavailable');
        case 'failed': return PT.t('livechat.loadFailed');
        case 'ended': return PT.t('livechat.ended');
        default: return this.messages.length ? null : PT.t('livechat.empty');
      }
    },

    /** The page goes to the background: no requests and no timer until it is in the foreground again (then a poll at once). */
    visibility: function () {
      if (this.stopped) return;
      if (document.hidden) {
        if (this.paused) return;
        this.paused = true; this.gen++; this.busy = false;
        clearTimeout(this.timer); this.timer = 0;
        return;
      }
      if (!this.paused) return;
      this.paused = false;
      if (this.state === 'loading' || this.state === 'live') {
        if (this.needsTokens || !this.token) this.fetchTokens(); else this.poll();
      }
    },

    fetchTokens: function () {
      var self = this, g = this.gen;
      if (this.busy || this.paused || this.stopped || this.state === 'ended' || this.state === 'unavailable') return;
      this.busy = true;
      PT.api.liveChatInfo(this.videoId).then(function (res) { self.handleTokens(res, g, false); },
        function () { self.handleTokens(null, g, true); });
    },

    handleTokens: function (res, g, error) {
      if (g !== this.gen || this.stopped) return;
      this.busy = false;
      if (error) { this.failed(); return; }
      var t = res && res.tokens;
      if (!t || !t.top) { this.tokens = null; this.state = 'unavailable'; this.changed(); return; }
      this.tokens = t; this.needsTokens = false;
      // without a Live chat token (YouTube gave none) the chat is read in Top chat
      if (this.mode === 'all' && !t.all) this.mode = 'top';
      this.token = this.mode === 'all' ? t.all : t.top;
      this.poll();
      this.changed();
    },

    poll: function () {
      var self = this, g = this.gen, t = this.token;
      if (this.busy || this.paused || this.stopped || !t || (this.state !== 'loading' && this.state !== 'live')) return;
      this.busy = true;
      PT.api.liveChat(t).then(function (page) { self.handlePoll(page, g, false); }, function () { self.handlePoll(null, g, true); });
    },

    handlePoll: function (page, g, error) {
      if (g !== this.gen || this.stopped) return;
      this.busy = false;
      if (error || !page) { this.failed(); return; }
      this.failures = 0;
      this.serverMs = typeof page.timeoutMs === 'number' ? page.timeoutMs : null;
      var changedNow = false, gone = page.removedIds || [], goneAuthors = page.removedAuthorIds || [];
      if (this.state === 'loading') { this.state = 'live'; changedNow = true; }
      if (gone.length) { this.messages = this.messages.filter(function (m) { return gone.indexOf(m.id) < 0; }); changedNow = true; }
      if (goneAuthors.length) { this.messages = this.messages.filter(function (m) { return goneAuthors.indexOf(m.authorId) < 0; }); changedNow = true; }
      if (page.messages && page.messages.length) {
        var have = {};
        this.messages.forEach(function (m) { have[m.id] = true; });
        page.messages.forEach(function (m) { if (!have[m.id]) { have[m.id] = true; this.messages.push(m); changedNow = true; } }, this);
      }
      if (this.messages.length > CHAT_KEEP) this.messages = this.messages.slice(this.messages.length - CHAT_KEEP);
      if (!page.continuation) { this.state = 'ended'; this.changed(); return; }   // no poll after this one: the chat has ended
      this.token = page.continuation;
      if (changedNow) this.changed();
      this.schedule(this.delay());
    },

    /** A request failed: the tokens are read again and the poll is tried once more, a little later. After a few failures in a row
     *  the chat waits for a retry. */
    failed: function () {
      this.failures++;
      this.needsTokens = true;
      if (this.failures >= CHAT_MAX_FAILURES) {
        clearTimeout(this.timer); this.timer = 0;
        this.state = 'failed';
        this.changed();
        return;
      }
      this.schedule(2000 * this.failures);
    },

    schedule: function (ms) {
      var self = this;
      if (this.paused || this.stopped) return;
      clearTimeout(this.timer);
      this.timer = setTimeout(function () {
        self.timer = 0;
        if (self.needsTokens) self.fetchTokens(); else self.poll();
      }, ms);
    },

    /** The wait before the next poll: what YouTube asks (10 s when it says nothing), kept within 1.5 s ... 10 s, then at most 3 s
     *  while the chat panel is open and 8 s otherwise. */
    delay: function () {
      var server = this.serverMs == null ? 10000 : this.serverMs;
      var base = Math.min(Math.max(server, 1500), 10000);
      return Math.min(base, this.panelOpen ? 3000 : 8000);
    },

    changed: function () { PT.emit('liveChat', this); }
  };

  /** The chat panel over the watch page, where the comments are: Top chat or Live chat (chips), the messages as they come in. The
   *  list follows the newest message until the viewer scrolls up; the pill brings it back. */
  function ChatPanel(session, onClose) {
    var self = this;
    this.session = session;
    this.followsLatest = true;
    this.rows = {};                   // message id -> its row
    this.modeKey = ''; this.stateKey = '';
    this.lazy = PT.lazyLoader(null);
    this.closeBtn = PT.iconButton('close', 22, 'cp-close', PT.t('common.close'));
    this.closeBtn.addEventListener('click', function () { onClose(); });
    this.modes = PT.chipBar(function (i) { session.setMode(i === 1 ? 'all' : 'top'); });
    this.list = h('div', { class: 'lc-list' });
    this.foot = h('div', { class: 'lc-foot', hidden: true });
    this.foot.addEventListener('click', function () { if (session.state === 'failed') session.retry(); });
    this.scroller = h('div', { class: 'scroll cp-scroll lc-scroll' }, this.list, this.foot);
    this.jump = h('button', { class: 'lc-jump', type: 'button', hidden: true, text: PT.t('livechat.jumpToLatest') });
    this.jump.addEventListener('click', function () { self.followsLatest = true; self.toBottom(); self.updateJump(); });
    this.stateView = PT.stateView();
    this.stateView.onAction = function () { session.retry(); };
    this.body = h('div', { class: 'cp-body' }, this.scroller, this.jump, this.stateView.el);
    this.el = h('div', { class: 'cpanel chatpanel' },
      h('div', { class: 'cp-bar' }, h('span', { class: 'cp-title', text: PT.t('livechat.title') }), h('span', { class: 'grow' }), this.closeBtn),
      this.modes.el, this.body);
    this.scroller.addEventListener('scroll', function () {
      var sc = self.scroller;
      self.followsLatest = sc.scrollHeight - sc.scrollTop - sc.clientHeight < 24;
      self.updateJump();
    });
    this.onChange = function (s) { if (s === self.session) self.refresh(); };
    PT.on('liveChat', this.onChange);
    session.setPanelOpen(true);
    this.refresh();
  }
  ChatPanel.prototype = {
    /** Called once the panel is on the page (it can only be scrolled to the newest message then). */
    onShown: function () { this.toBottom(); },

    destroy: function () {
      PT.off('liveChat', this.onChange);
      this.lazy.disconnect();
      this.session.setPanelOpen(false);
    },

    refresh: function () {
      this.updateModes();
      this.sync();
      this.updateStateView();
      this.updateFoot();
      this.updateJump();
    },

    toBottom: function () { this.scroller.scrollTop = this.scroller.scrollHeight; },

    /** Makes the rows match the messages: the new ones are added at the end, the removed ones go. With the viewer up the list, the
     *  row at the top of the view keeps its place. */
    sync: function () {
      var self = this, s = this.session, sc = this.scroller;
      var anchor = null, aoff = 0;
      if (!this.followsLatest && sc.clientHeight) {
        var top0 = sc.getBoundingClientRect().top, kids = this.list.children;
        for (var i = 0; i < kids.length; i++) {
          var r = kids[i].getBoundingClientRect();
          if (r.bottom > top0) { anchor = kids[i]; aoff = r.top - top0; break; }
        }
      }
      var keep = {};
      s.messages.forEach(function (m) { keep[m.id] = true; });
      Object.keys(this.rows).forEach(function (id) {
        if (!keep[id]) { PT.remove(self.rows[id]); delete self.rows[id]; }
      });
      var frag = document.createDocumentFragment();
      s.messages.forEach(function (m) {
        if (self.rows[m.id]) return;
        var row = self.rowFor(m);
        self.rows[m.id] = row;
        frag.appendChild(row);
      });
      this.list.appendChild(frag);
      if (this.followsLatest) this.toBottom();
      else if (anchor && anchor.parentNode === this.list) {
        sc.scrollTop += (anchor.getBoundingClientRect().top - sc.getBoundingClientRect().top) - aoff;
      }
    },

    rowFor: function (m) {
      var lazy = this.lazy;
      var av = PT.mkImg('avatar lc-avatar');
      lazy.set(av, m.avatar);
      var head = h('div', { class: 'lc-head' }, h('span', { class: 'lc-name', text: m.author || '' }));
      var badge = badgeOf(m);
      if (badge) head.appendChild(h('span', { class: 'lc-badge ' + badge.cls, text: badge.text }));
      var main = h('div', { class: 'lc-main' }, head, messageBody(m, lazy));
      if (m.kind !== 'superChat' && m.kind !== 'superSticker') return h('div', { class: 'lc-row' }, av, main);
      // a Super Chat or Super Sticker: a card in the colours it was bought with, the amount on top (the header colour, or the body's)
      var body = hexColor(m.bodyColor), head2 = hexColor(m.headerColor) || body;
      var amount = h('div', { class: 'lc-amount', text: m.amount || '' });
      var card = h('div', { class: 'lc-card' }, amount, h('div', { class: 'lc-card-body' }, av, main));
      if (body) { card.style.backgroundColor = body; card.style.color = textOn(body); }
      if (head2) { amount.style.backgroundColor = head2; amount.style.color = textOn(head2); }
      return h('div', { class: 'lc-row paid' }, card);
    },

    updateModes: function () {
      var s = this.session;
      var titles = s.tokens && s.tokens.all ? [PT.t('livechat.top'), PT.t('livechat.all')] : [PT.t('livechat.top')];
      var sel = titles.length > 1 && s.mode === 'all' ? 1 : 0;
      var key = titles.join('|') + '#' + sel;
      if (key === this.modeKey) return;
      this.modeKey = key;
      this.modes.set(titles, sel);
    },

    /** With no message to show: the loading spinner, "no messages", the end, "no chat", or the failure with its retry button. */
    updateStateView: function () {
      var s = this.session, v = this.stateView;
      if (s.messages.length) { v.hide(); this.stateKey = ''; return; }
      var key = s.state;
      if (key === this.stateKey) return;
      this.stateKey = key;
      if (key === 'loading') v.loading();
      else if (key === 'failed') v.show('cloud_off', PT.t('common.error'), null, PT.t('common.retry'));
      else v.show('info', PT.t(key === 'live' ? 'livechat.empty' : key === 'ended' ? 'livechat.ended' : 'livechat.unavailable'));
    },

    /** The row after the messages: the end of the chat, or a read that failed (tapping it asks again). */
    updateFoot: function () {
      var s = this.session, f = this.foot;
      var on = s.messages.length > 0 && (s.state === 'ended' || s.state === 'failed');
      f.hidden = !on;
      if (!on) return;
      var failed = s.state === 'failed', text = failed ? PT.t('livechat.loadFailed') : PT.t('livechat.ended');
      if (f.textContent !== text) f.textContent = text;
      f.classList.toggle('lc-retry', failed);
    },

    updateJump: function () { this.jump.hidden = this.followsLatest || !this.session.messages.length; }
  };

  // ---------------------------------------------------------------------------------------------------------------
  // the watch surface
  // ---------------------------------------------------------------------------------------------------------------
  var W = PT.watch = {
    isActive: false,
    progress: 0,
    dy: 0,                        // vertical offset in px while the surface slides in from / out to below the screen
    video: null, info: null, firstComments: null, playlistId: null
  };
  var root, appEl, tabbarEl, playerHost, controls, header, related, body, mainEl, sideEl, miniEl, commentsHost, upNextHeader;
  var embedLayer, embedBar, embedTitle, embedNote, embedOpen;
  var miniTitle, miniChannel, miniPlay, miniProgress, panel = null, panelHist = null, expandHist = null;
  var cancelAnim = null, cssFullscreen = false, nativeFullscreen = false, split = false, wideHeader = false;
  var live = null;                // the LiveChat of the video on screen, while it is on air (see refreshLive)

  W.init = function (app, tabbar) {
    appEl = app; tabbarEl = tabbar;
    root = h('div', { class: 'watch', hidden: true });
    controls = new PT.Controls();
    controls.onCollapse = function () { W.setMinimized(true, true); };
    controls.onFullscreen = function () { W.toggleFullscreen(); };
    controls.onSettings = function () { W.showSettings(); };
    controls.onCaptions = function () { W.showCaptions(); };
    PT.player.video.classList.add('pvideo');
    // YouTube's embedded player (see 06b-embed.js) sits on top of the video and the controls when the server cannot get the streams;
    // the small chevron on it is the way back to the mini player, because the embed's own surface swallows every touch
    embedLayer = PT.embed.layerElement();
    PT.embed.layer = embedLayer;
    var embedCollapse = PT.iconButton('keyboard_arrow_down', 30, 'embed-collapse', 'minimize');
    embedCollapse.addEventListener('click', function () { W.setMinimized(true, true); });
    embedLayer.appendChild(embedCollapse);
    playerHost = h('div', { class: 'w-player' }, PT.player.video, controls.el, embedLayer);

    header = new Header();
    // the note under the player: why the embedded player is used, and the way out to YouTube itself
    embedTitle = h('div', { class: 'eb-title' });
    embedNote = h('div', { class: 'eb-note' });
    embedOpen = h('a', { class: 'eb-open', target: '_blank', rel: 'noopener' });
    embedBar = h('div', { class: 'embed-bar', hidden: true }, embedTitle, embedNote, embedOpen);
    header.el.insertBefore(embedBar, header.el.firstChild);
    header.onChannel = function () { var v = header.video; if (v) PT.router.openChannel(v.channelId, v.channelName); };
    header.onOpenComments = function () { W.openComments(); };
    upNextHeader = PT.upNextRow();
    upNextHeader.el.classList.add('standalone');

    related = new PT.FeedView({
      refresh: false, endpoint: 'next', cls: 'related',
      scroller: h('div'),
      fetchFirst: function () { return fetchRelated(); },
      emptyTitle: '', play: function (v) { PT.router.play(v); }
    });
    body = h('div', { class: 'w-body scroll' }, header.el, related.el);
    mainEl = h('div', { class: 'w-main scroll', hidden: true });
    sideEl = h('div', { class: 'w-side scroll', hidden: true });

    miniTitle = h('div', { class: 'mini-title' });
    miniChannel = h('div', { class: 'mini-channel' });
    miniPlay = PT.iconButton('pause', 26, 'mini-play', 'play / pause');
    var miniClose = PT.iconButton('close', 24, 'mini-close', PT.t('common.close'));
    miniProgress = h('div', { class: 'mini-progress' });
    miniEl = h('div', { class: 'w-mini' }, miniProgress, h('div', { class: 'mini-txt' }, miniTitle, miniChannel), miniPlay, miniClose);
    miniPlay.addEventListener('click', function (e) { e.stopPropagation(); PT.player.toggle(); });
    miniClose.addEventListener('click', function (e) { e.stopPropagation(); W.closePlayer(); });
    commentsHost = h('div', { class: 'w-comments', hidden: true });

    root.appendChild(miniEl); root.appendChild(body); root.appendChild(mainEl); root.appendChild(sideEl);
    root.appendChild(commentsHost); root.appendChild(playerHost);
    app.appendChild(root);

    PT.on('playerItem', itemChanged);
    PT.on('player', miniState);
    PT.on('playerItem', syncEmbed);
    PT.on('playerItem', refreshLive);
    PT.on('player', syncEmbed);
    PT.on('settings', syncEmbed);
    PT.on('videoFullscreen', function () {
      // the OS video player opened or closed: after it Safari can leave the page scrolled or the viewport stale
      if (PT.player.videoFullscreen.active) return;
      try { window.scrollTo(0, 0); } catch (e) { /* ignore */ }
      [0, 250, 800].forEach(function (ms) { setTimeout(function () { W.layout(); }, ms); });
    });
    PT.on('theme', function () { /* css variables handle it */ });
    setInterval(tickMini, 500);
    window.addEventListener('resize', function () { W.layout(); });
    window.addEventListener('orientationchange', function () { setTimeout(function () { W.layout(); }, 120); });
    ['fullscreenchange', 'webkitfullscreenchange'].forEach(function (ev) {
      document.addEventListener(ev, function () {
        nativeFullscreen = !!(document.fullscreenElement || document.webkitFullscreenElement);
        if (!nativeFullscreen && W.progress === 0) cssFullscreen = false;
        W.layout();
      });
    });

    // drag the player down to minimise it (and the mini player up to open it)
    var panStart = 0;
    PT.drag(root, {
      axis: 'y',
      start: function (x, y, e) {
        if (!W.isActive) return false;
        if (e.target.closest && e.target.closest('.seekbar, .filmstrip, .sheet-root')) return false;
        if (W.progress < 0.02) {
          if (W.fullscreenLayout()) return false;
          var r = root.getBoundingClientRect(), ph = playerHost.getBoundingClientRect();
          if (split && x > ph.right) return false;
          return y <= ph.bottom;
        }
        return true;
      },
      begin: function () { panStart = W.progress; if (cancelAnim) { cancelAnim(); cancelAnim = null; } },
      move: function (dx, dy) {
        var travel = Math.max(1, miniY());
        W.progress = PT.clamp(panStart + dy / travel, 0, 1);
        W.layout();
      },
      end: function (dx, dy, vx, vy) {
        var target = W.progress > 0.5 ? 1 : 0;
        if (vy > 700) target = 1; else if (vy < -700) target = 0;
        W.setMinimized(target === 1, true);
      }
    });
    root.addEventListener('click', function (e) {
      if (W.progress > 0.5 && !(e.target.closest && e.target.closest('button'))) W.setMinimized(false, true);
    });
    W.layout();
  };

  function miniY() { return appEl.clientHeight - tabbarEl.offsetHeight - MINI_H; }

  W.fullscreenLayout = function () {
    return W.progress === 0 && fullscreenWanted();
  };
  function phoneLandscape() {
    var vw = appEl.clientWidth, vh = appEl.clientHeight;
    return PT.hasTouch && Math.min(vw, vh) < 600 && vw > vh;
  }
  function fullscreenWanted() { return nativeFullscreen || cssFullscreen || phoneLandscape(); }

  // geometry ------------------------------------------------------------------------------------------------------
  W.layout = function () {
    if (!root || !appEl) return;
    var vw = appEl.clientWidth, vh = appEl.clientHeight;
    var fs = W.progress === 0 && fullscreenWanted();
    var rot = fs && cssFullscreen && !nativeFullscreen && vh > vw;
    PT.view.rot = rot;
    var Wd = rot ? vh : vw, Hs = rot ? vw : vh;
    var p = W.progress;
    var tabH = tabbarEl.offsetHeight;
    var my = vh - tabH - MINI_H;
    var wasSplit = split;
    split = !fs && Wd >= 900 && Wd > Hs;
    var pw = split ? Math.floor(Wd * 0.6875) : Wd;
    var y = rot ? 0 : PT.lerp(0, my, p), hh = rot ? Hs : PT.lerp(Hs, MINI_H, p);
    var s = root.style;
    s.left = '0'; s.top = (y + W.dy) + 'px'; s.width = Wd + 'px'; s.height = hh + 'px';
    s.transformOrigin = '0 0';
    s.transform = rot ? 'translate3d(' + vw + 'px,0,0) rotate(90deg)' : '';
    root.classList.toggle('fs', fs);
    root.classList.toggle('split', split);
    wideHeader = Wd >= 600;
    header.el.classList.toggle('wide', wideHeader);

    var px, py, pwid, phei;
    if (p === 0 && fs) { px = 0; py = 0; pwid = Wd; phei = hh; }
    else {
      var exH = Math.round(pw * 9 / 16);
      px = PT.lerp(0, 0, p); py = PT.lerp(0, 0, p);
      pwid = PT.lerp(pw, MINI_VIDEO_W, p); phei = PT.lerp(exH, MINI_H, p);
    }
    var ps = playerHost.style;
    ps.left = px + 'px'; ps.top = py + 'px'; ps.width = pwid + 'px'; ps.height = phei + 'px';
    var contentTop = py + phei;
    var alpha = Math.max(0, 1 - p * 3);
    var visible = alpha > 0.01 ? 'visible' : 'hidden';

    if (split !== wasSplit) arrange();
    var bs = body.style;
    if (split) {
      bs.display = 'none';
      mainEl.hidden = false; sideEl.hidden = false;
      var ms = mainEl.style; ms.left = '0'; ms.top = contentTop + 'px'; ms.width = pw + 'px'; ms.height = Math.max(0, hh - contentTop) + 'px';
      ms.opacity = alpha; ms.visibility = visible;
      var paneTop = PT.lerp(0, hh, p);
      var ss = sideEl.style; ss.left = pw + 'px'; ss.top = paneTop + 'px'; ss.width = (Wd - pw) + 'px'; ss.height = Math.max(0, hh - paneTop) + 'px';
      ss.opacity = alpha; ss.visibility = visible;
      commentsHost.style.left = pw + 'px'; commentsHost.style.top = paneTop + 'px';
      commentsHost.style.width = (Wd - pw) + 'px'; commentsHost.style.height = Math.max(0, hh - paneTop) + 'px';
    } else {
      mainEl.hidden = true; sideEl.hidden = true;
      bs.display = '';
      bs.left = '0'; bs.top = contentTop + 'px'; bs.width = Wd + 'px'; bs.height = Math.max(0, hh - contentTop) + 'px';
      bs.opacity = alpha; bs.visibility = visible;
      commentsHost.style.left = '0'; commentsHost.style.top = contentTop + 'px';
      commentsHost.style.width = Wd + 'px'; commentsHost.style.height = Math.max(0, hh - contentTop) + 'px';
    }
    commentsHost.style.opacity = alpha;
    commentsHost.style.visibility = visible;
    var cs = controls.el.style;
    cs.opacity = String(Math.max(0, 1 - p * 4));
    cs.pointerEvents = p < 0.05 ? '' : 'none';
    embedLayer.style.pointerEvents = p < 0.05 ? '' : 'none';             // a tap on the mini player opens it, not the embed inside
    controls.setFullscreen(p === 0 && fs, p === 0 && (nativeFullscreen || cssFullscreen));
    miniEl.style.width = Wd + 'px';
    miniEl.style.opacity = String(PT.clamp((p - 0.5) * 2, 0, 1));
    miniEl.style.pointerEvents = p > 0.5 ? '' : 'none';
    root.classList.toggle('minimized', p > 0.5);
    controls.layoutScrub();
  };

  /** The embedded player (when the server is refused by YouTube) replaces the video and the controls; the note says why. */
  function syncEmbed() {
    var P = PT.player, on = P.embedActive;
    embedLayer.hidden = !on;
    controls.el.classList.toggle('embedding', on);
    var show = !!(P.restricted && P.current);
    embedBar.hidden = !show;
    if (!show) return;
    embedTitle.textContent = PT.t('embed.title');
    embedNote.textContent = on ? PT.t('embed.note') : '';
    embedNote.hidden = !on;
    embedOpen.textContent = PT.t('embed.openYouTube');
    embedOpen.href = 'https://www.youtube.com/watch?v=' + encodeURIComponent(P.current.id);
  }

  /** Where the details and the related list sit: one column, or (wide screens held sideways) two panes. */
  function arrange() {
    if (split) {
      mainEl.appendChild(header.el);
      PT.clear(sideEl);
      sideEl.appendChild(upNextHeader.el);
      sideEl.appendChild(related.el);
      header.upNext.el.hidden = true;
    } else {
      PT.clear(body);
      body.appendChild(header.el);
      body.appendChild(related.el);
      header.upNext.el.hidden = false;
    }
  }

  function animateTo(target, ms, then) {
    if (cancelAnim) cancelAnim();
    var from = W.progress;
    cancelAnim = PT.tween(from, target, ms, PT.ease.inOut, function (v) { W.progress = v; W.layout(); }, function () {
      cancelAnim = null; W.progress = target; W.layout(); if (then) then(); emitMini();
    });
  }

  function emitMini() { PT.emit('mini'); }

  // presentation --------------------------------------------------------------------------------------------------
  W.start = function (v, queue, playlistId) {
    if (PT.player.pip.active) PT.player.pip.toggle();     // a new video goes to the inline player, not to a PiP window of the old one
    var was = W.isActive;
    W.isActive = true;
    root.hidden = false;
    hidePanel(false);
    PT.subtitles.clear();
    configureMini(v);
    loadContent(v, playlistId);
    PT.player.play(v, queue, playlistId);
    if (!was) {                                                            // slides in from below the screen
      if (cancelAnim) cancelAnim();
      W.progress = 0; W.dy = appEl.clientHeight; W.layout();
      cancelAnim = PT.tween(W.dy, 0, 300, PT.ease.out, function (v) { W.dy = v; W.layout(); }, function () {
        cancelAnim = null; W.dy = 0; W.layout(); emitMini();
      });
    } else if (W.progress > 0.001) animateTo(0, 280);
    else { W.layout(); emitMini(); }
    if (!expandHist) expandHist = PT.hist.push(function (fromPop) { expandHist = null; W.backPressed(); });
  };

  W.setMinimized = function (min, animated, fromHistory) {
    if (!W.isActive) return;
    if (min && W.fullscreenLayout()) W.exitFullscreen();
    if (min && panel) hidePanel(true);
    if (min && expandHist && !fromHistory) { var e = expandHist; expandHist = null; PT.hist.release(e); }
    if (!min && !expandHist) expandHist = PT.hist.push(function () { expandHist = null; W.setMinimized(true, true, true); });
    if (fromHistory) expandHist = null;
    var target = min ? 1 : 0;
    if (animated === false) { W.progress = target; W.layout(); emitMini(); return; }
    animateTo(target, 280);
  };

  /** The browser's back button: close the comments panel first, then minimise. */
  W.backPressed = function () {
    if (panel) { hidePanel(true, true); expandHist = PT.hist.push(function () { expandHist = null; W.backPressed(); }); return; }
    W.setMinimized(true, true, true);
  };

  W.closePlayer = function () {
    stopLive(false);
    if (PT.player.pip.active) PT.player.pip.toggle();
    PT.player.stop();
    PT.subtitles.clear();
    hidePanel(false);
    W.exitFullscreen();
    if (expandHist) { var e = expandHist; expandHist = null; PT.hist.release(e); }
    W.isActive = false;
    if (cancelAnim) cancelAnim();
    cancelAnim = PT.tween(W.dy, MINI_H + 90, 220, PT.ease.in, function (v) { W.dy = v; W.layout(); }, function () {
      cancelAnim = null; root.hidden = true; W.progress = 0; W.dy = 0; W.layout(); emitMini();
    });
  };

  // fullscreen ----------------------------------------------------------------------------------------------------
  /** Can the whole player (with the app's own controls) go fullscreen through the Fullscreen API?  Not on iPhone / iPod touch,
   *  and not in a Home Screen app on iPad (Safari does not grant it there): iOS then has only its own video player. */
  function elementFullscreenAvailable() {
    var el = root || document.documentElement;
    var req = el.requestFullscreen || el.webkitRequestFullscreen || el.mozRequestFullScreen;
    var iphone = /iPhone|iPod/.test(navigator.userAgent);
    return !!(req && !iphone && (document.fullscreenEnabled || document.webkitFullscreenEnabled) && !(PT.isIOS && PT.standalone));
  }
  /** What the fullscreen button does here:  'element' = Fullscreen API on the player;  'video' = the OS video player (iOS: the only
   *  fullscreen that really covers the screen; it brings its own controls);  'css' = the app fills the browser window. */
  W.fullscreenRoute = function () {
    if (elementFullscreenAvailable()) return 'element';
    if (PT.isIOS && PT.settings.iosFullscreen !== 'app' && PT.player.videoFullscreen.supported) return 'video';
    return 'css';
  };
  /** True where the setting "OS player / in the app" means something (iOS without an element fullscreen). */
  W.hasFullscreenChoice = function () { return !!(PT.isIOS && !elementFullscreenAvailable()); };
  W.fullscreenInfo = function () {
    return W.fullscreenRoute() + ' (element API ' + (elementFullscreenAvailable() ? 'yes' : 'no') + ', ' + PT.player.videoFullscreen.info() + ')';
  };

  W.toggleFullscreen = function () {
    var P = PT.player;
    if (P.videoFullscreen.active) { P.videoFullscreen.exit(); return; }
    if (nativeFullscreen || cssFullscreen) { W.exitFullscreen(); return; }
    // (a phone held sideways is laid out like fullscreen but is not one: the button makes it real)
    var route = W.fullscreenRoute();
    if (route === 'video' && P.videoFullscreen.enter()) return;
    if (route === 'element') {
      var el = root, req = el.requestFullscreen || el.webkitRequestFullscreen || el.mozRequestFullScreen;
      // refused (or not allowed here after all): iOS still has its own video player, anything else fills the window
      var refused = function () {
        if (PT.isIOS && PT.settings.iosFullscreen !== 'app' && P.videoFullscreen.enter()) return;
        cssFullscreen = true; W.layout();
      };
      try {
        var r = req.call(el);
        if (r && r.catch) r.catch(refused);
        if (screen.orientation && screen.orientation.lock) screen.orientation.lock('landscape').catch(PT.noop);
      } catch (e) { refused(); }
    } else cssFullscreen = true;
    W.layout();
  };
  W.exitFullscreen = function () {
    cssFullscreen = false;
    if (PT.player.videoFullscreen.active) PT.player.videoFullscreen.exit();
    if (document.fullscreenElement || document.webkitFullscreenElement) {
      try { (document.exitFullscreen || document.webkitExitFullscreen).call(document); } catch (e) { /* ignore */ }
      try { if (screen.orientation && screen.orientation.unlock) screen.orientation.unlock(); } catch (e) { /* ignore */ }
    }
    nativeFullscreen = false;
    W.layout();
  };

  // mini player ---------------------------------------------------------------------------------------------------
  function configureMini(v) {
    miniTitle.textContent = v.title || '';
    miniChannel.textContent = v.channelName || '';
    miniState();
  }
  function miniState() {
    var st = PT.player.state;
    PT.setIcon(miniPlay, st === 'playing' || st === 'buffering' ? 'pause' : 'play_arrow', 26);
  }
  function tickMini() {
    if (!W.isActive || W.progress < 0.5) return;
    var P = PT.player, d = P.duration, f = d > 0 ? P.currentTime / d : 0;
    miniProgress.style.width = (PT.clamp(f, 0, 1) * 100) + '%';
  }
  W.miniInset = function () { return W.isActive && W.progress > 0.5 ? MINI_H : 0; };

  // content -------------------------------------------------------------------------------------------------------
  function loadContent(v, playlistId) {
    stopLive(false);
    W.video = v; W.playlistId = playlistId || null; W.info = null; W.firstComments = null;
    related.clear();
    body.scrollTop = 0; mainEl.scrollTop = 0; sideEl.scrollTop = 0;
    header.configurePreview(v);
    related.reload();
  }

  function fetchRelated() {
    var v = W.video;
    if (!v) return Promise.resolve({ items: [] });
    related.endpoint = 'next';
    var vid = v.id;
    return PT.api.watch(vid, W.playlistId).then(function (w) {
      if (!W.video || W.video.id !== vid) return { items: [] };
      applyInfo(w);
      var page = w.related;
      if (w.queue && w.queue.length) {
        var after = w.queue.slice(w.queueIndex + 1).map(function (x) { return { type: 'video', video: x }; });
        page = { items: after.concat(page.items), sections: page.sections, continuation: page.continuation };
      }
      return page;
    });
  }

  function applyInfo(w) {
    W.info = w;
    header.configureInfo(w);
    refreshLive();
    var merged = header.video;
    if (merged) {
      configureMini(merged);
      PT.player.updateMetadata(merged);
      PT.store.updateHistoryVideo(merged);
      PT.channelDirectory.learnVideo(merged);
    }
    var next = [];
    if (w.autoplay) next.push(w.autoplay);
    (w.related.items || []).forEach(function (it) { if (it.type === 'video') next.push(it.video); });
    PT.player.upNext = next;
    PT.player.chapters = PT.chapters.parse(w.description);
    if (w.queue && w.queue.length) PT.player.adoptQueue(w.queue, w.videoId, W.playlistId);
    if (w.commentsToken) {
      PT.api.comments(w.commentsToken).then(function (page) {
        if (!W.video || W.video.id !== w.videoId) return;
        W.firstComments = page;
        header.configureComment(page.comments[0] || null);
      }, PT.noop);
    }
    var v = W.video;
    if (v) PT.account.loadWatchState(v).then(function (s) { if (s && W.video && W.video.id === v.id) header.applyAccount(s); });
  }

  /** The player moved on by itself (autoplay / queue): follow it. */
  function itemChanged() {
    var P = PT.player;
    if (P.current && W.isActive && (!W.video || P.current.id !== W.video.id)) {
      configureMini(P.current);
      loadContent(P.current, P.playlistId);
      hidePanel(false);
    }
  }

  // comments ------------------------------------------------------------------------------------------------------
  /** The comments of the video, or (while it is on air) its live chat: the card of the page opens whichever it shows. */
  W.openComments = function () {
    if (live) { openChat(); return; }
    var info = W.info;
    if (!info || !info.commentsToken) return;
    presentPanel(new CommentsPanel(info.commentsToken, info.commentSortTokens, info.commentCount, W.firstComments, function () { hidePanel(true); }));
  };

  function openChat() {
    if (!live) return;
    presentPanel(new ChatPanel(live, function () { hidePanel(true); }));
  }

  /** Shows a panel (the comments or the chat) over the watch page, sliding up from the bottom. Back closes it. */
  function presentPanel(p) {
    hidePanel(false);
    panel = p;
    commentsHost.appendChild(p.el);
    commentsHost.hidden = false;
    commentsHost.style.transition = 'none';
    commentsHost.style.transform = 'translate3d(0,100%,0)';
    void commentsHost.offsetHeight;
    commentsHost.style.transition = 'transform .25s cubic-bezier(.2,.8,.2,1)';
    commentsHost.style.transform = 'translate3d(0,0,0)';
    if (p.onShown) p.onShown();
    panelHist = PT.hist.push(function () { panelHist = null; hidePanel(true, true); });
  }

  /** Takes the panel away (the comments or the chat), animated when asked. `fromHistory`: the browser's back button did it already. */
  function hidePanel(animated, fromHistory) {
    if (!panel) return;
    var p = panel; panel = null;
    if (p.closeReplies) p.closeReplies(!!fromHistory);     // the replies are the newer history entry: they go first
    if (panelHist && !fromHistory) { var e = panelHist; panelHist = null; PT.hist.release(e); }
    if (fromHistory) panelHist = null;
    var finish = function () {
      p.destroy(); PT.remove(p.el);
      if (!panel) { commentsHost.hidden = true; commentsHost.style.transform = ''; commentsHost.style.transition = ''; }
    };
    if (animated) {
      commentsHost.style.transition = 'transform .22s ease-in';
      commentsHost.style.transform = 'translate3d(0,100%,0)';
      setTimeout(finish, 230);
    } else finish();
  }

  // live chat -----------------------------------------------------------------------------------------------------
  /** Is the video on screen on air?  The player's answer for it decides (its isLiveNow); until the player has one, the watch page's
   *  text-based answer (isLive) stands. */
  function onAirNow() {
    var v = W.video, w = W.info, P = PT.player;
    if (!v || !w || !P.current || P.current.id !== v.id) return false;
    var pi = P.info;
    if (pi && pi.videoId === v.id && typeof pi.isLiveNow === 'boolean') return pi.isLiveNow;
    return !!w.isLive;
  }

  /** The chat runs exactly while the video on screen is on air (also while the page is minimised); it stops with the player, with
   *  another video, and when the stream goes off air (its chat panel closes with it). */
  function refreshLive() {
    var id = W.isActive && onAirNow() ? W.video.id : null;
    if (live ? live.videoId === id : !id) return;
    stopLive(true);
    if (id) { live = new LiveChat(id); header.setLive(live); live.start(); }
  }

  function stopLive(animated) {
    if (!live) return;
    var s = live;
    live = null;
    s.stop();
    header.setLive(null);
    if (panel && panel.session === s) hidePanel(!!animated);
  }

  // player menus --------------------------------------------------------------------------------------------------
  function qualityLabel(hgt) { return hgt === 0 ? PT.t('player.auto') : hgt + 'p'; }

  W.showSettings = function () {
    var P = PT.player;
    var acts = [
      { title: PT.t('player.quality'), icon: 'hd', subtitle: qualityLabel(P.maxHeight), handler: W.showQuality },
      { title: PT.t('player.speed'), icon: 'speed', subtitle: P.speed === 1 ? PT.t('player.normal') : P.speed + 'x', handler: W.showSpeed },
      { title: PT.t('player.captions'), icon: 'closed_caption', subtitle: PT.subtitles.current ? PT.subtitles.current.name : PT.t('player.captionsOff'), handler: W.showCaptions },
      { title: PT.t('player.loop'), icon: 'repeat', checked: P.loops, handler: function () { P.loops = !P.loops; PT.emit('player'); } },
      { title: PT.t('player.sleep'), icon: 'timer', subtitle: (P.sleepEndsAt || P.sleepAtEnd) ? '●' : PT.t('player.sleepOff'), handler: W.showSleep }
    ];
    var audio = P.audioOptions();
    if (audio.length > 1) {
      var sel = audio.filter(function (o) { return o.isSelected; })[0];
      acts.splice(3, 0, { title: PT.t('player.audio'), icon: 'audiotrack', subtitle: sel ? sel.title : null, handler: W.showAudioTracks });
    }
    acts.push({ title: PT.t('player.stats'), icon: 'analytics', checked: P.showsStats, handler: function () { P.showsStats = !P.showsStats; controls.refreshStats(); PT.emit('player'); } });
    if (P.chapters.length >= 2) {
      var cur = PT.chapters.current(P.chapters, P.currentTime);
      acts.unshift({ title: PT.t('player.chapters'), icon: 'format_list_bulleted', subtitle: cur ? cur.title : null, handler: W.showChapters });
    }
    PT.sheet.show({ title: PT.t('player.settings'), actions: acts });
  };

  W.showChapters = function () {
    var P = PT.player, now = PT.chapters.current(P.chapters, P.currentTime);
    PT.sheet.show({ title: PT.t('player.chapters'), reveal: true, actions: P.chapters.map(function (c) {
      return { title: c.title, subtitle: PT.fmt.duration(c.start), checked: !!now && c.start === now.start, handler: function () { P.seek(c.start); } };
    }) });
  };

  /** Only offered when the video has several audio tracks. "Automatic" follows the language of the viewer. */
  W.showAudioTracks = function () {
    var P = PT.player, auto = !PT.settings.preferredAudio;
    var acts = [{ title: PT.t('player.audioAuto'), checked: auto, handler: function () { P.selectAutomaticAudio(); } }];
    P.audioOptions().forEach(function (o) {
      acts.push({ title: o.title, checked: !auto && o.isSelected, handler: function () { P.selectAudio(o); } });
    });
    PT.sheet.show({ title: PT.t('player.audio'), reveal: true, actions: acts });
  };

  W.showQuality = function () {
    var P = PT.player;
    var options = [0, 1080, 720, 480, 360, 240, 144];
    var m = P.info && P.info.maxHeight;
    if (m > 0) options = options.filter(function (x) { return x === 0 || x <= Math.max(m, 144); });
    PT.sheet.show({ title: PT.t('player.quality'), reveal: true, actions: options.map(function (x) {
      return { title: qualityLabel(x), checked: x === P.maxHeight, handler: function () { P.setMaxHeight(x); } };
    }) });
  };

  W.showSpeed = function () {
    var P = PT.player;
    PT.sheet.show({ title: PT.t('player.speed'), reveal: true, actions: [0.25, 0.5, 0.75, 1, 1.25, 1.5, 1.75, 2].map(function (s) {
      return { title: s === 1 ? PT.t('player.normal') : s + 'x', checked: s === P.speed, handler: function () { P.setSpeed(s); } };
    }) });
  };

  W.showCaptions = function () {
    var S = PT.subtitles;
    var acts = [{ title: PT.t('player.captionsOff'), checked: !S.isEnabled, handler: function () { S.disable(); } }];
    S.tracks.forEach(function (t) {
      acts.push({ title: t.name, checked: !!S.current && S.current.i === t.i, handler: function () { S.select(t); } });
    });
    PT.sheet.show({ title: PT.t('player.captions'), reveal: true, actions: acts });
  };

  W.showSleep = function () {
    var P = PT.player;
    var acts = [{ title: PT.t('player.sleepOff'), handler: function () { P.setSleepTimer(null); } }];
    [10, 15, 30, 45, 60].forEach(function (m) { acts.push({ title: PT.t('player.sleepMinutes', String(m)), handler: function () { P.setSleepTimer(m); } }); });
    acts.push({ title: PT.t('player.sleepEnd'), handler: function () { P.setSleepTimer(null, true); } });
    PT.sheet.show({ title: PT.t('player.sleep'), actions: acts });
  };

  W.controls = function () { return controls; };
  /** For tests: the CSS full screen that turns the player on its side on a phone held upright. */
  W.debugCssFullscreen = function (on) { cssFullscreen = on; nativeFullscreen = false; W.layout(); };
})(window.PT);
