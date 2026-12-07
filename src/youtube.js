// ==UserScript==
// @match https://www.youtube.com/*
// @match https://m.youtube.com/*
// @match https://music.youtube.com/*
// @match https://www.youtube-nocookie.com/*
// ==/UserScript==

// YouTube ad blocking (only injected when the ad blocker is on).
// Video ads arrive inside the player response, from the same servers as the video,
// so they cannot be blocked at the network level: they are stripped from the data
// before the player reads it (like uBlock Origin's json-prune filter).
(() => {
    'use strict';
    const AD_KEYS = ['adPlacements', 'adSlots', 'playerAds', 'adBreakHeartbeatParams'];

    const hasAds = (o) => o && typeof o === 'object' &&
        (AD_KEYS.some((k) => k in o) || (o.playerResponse && typeof o.playerResponse === 'object'));

    const prune = (o) => {
        if (!o || typeof o !== 'object')
            return o;
        for (const k of AD_KEYS)
            delete o[k];
        if (o.playerResponse && typeof o.playerResponse === 'object')
            prune(o.playerResponse);
        return o;
    };

    // 1. First video's data, embedded in the page.
    let initial;
    try {
        Object.defineProperty(window, 'ytInitialPlayerResponse', {
            configurable: true,
            get: () => initial,
            set: (v) => { initial = prune(v); },
        });
    } catch (e) { /* already defined */ }

    // 2. Subsequent videos: JSON responses from the player API.
    const parse = JSON.parse;
    JSON.parse = function (...args) {
        const r = parse.apply(this, args);
        return hasAds(r) ? prune(r) : r;
    };
    const json = Response.prototype.json;
    Response.prototype.json = function (...args) {
        return json.apply(this, args).then((r) => (hasAds(r) ? prune(r) : r));
    };

    // 3. Ads on the home page, the sidebar and below the video.
    const css = `
        ytd-ad-slot-renderer, ytd-in-feed-ad-layout-renderer, ytd-banner-promo-renderer,
        ytd-promoted-sparkles-web-renderer, ytd-promoted-video-renderer, ytd-display-ad-renderer,
        ytd-statement-banner-renderer, ytd-player-legacy-desktop-watch-ads-renderer,
        ytd-rich-item-renderer:has(> #content > ytd-ad-slot-renderer),
        #masthead-ad, #player-ads, .ytp-ad-overlay-container, .ytp-featured-product,
        ytd-engagement-panel-section-list-renderer[target-id="engagement-panel-ads"]
        { display: none !important; }`;
    const addStyle = () => {
        const style = document.createElement('style');
        style.textContent = css;
        (document.head || document.documentElement).appendChild(style);
    };
    if (document.documentElement)
        addStyle();
    else
        document.addEventListener('DOMContentLoaded', addStyle, { once: true });

    // 4. Fallback: if an ad still starts, skip it.
    setInterval(() => {
        const player = document.querySelector('.html5-video-player.ad-showing');
        if (!player)
            return;
        const skip = player.querySelector('.ytp-ad-skip-button, .ytp-ad-skip-button-modern, .ytp-skip-ad-button');
        if (skip) {
            skip.click();
            return;
        }
        const video = player.querySelector('video');
        if (video && Number.isFinite(video.duration) && video.duration > 0) {
            video.muted = true;
            video.currentTime = video.duration;
        }
    }, 300);
})();
