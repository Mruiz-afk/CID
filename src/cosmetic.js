// Element hiding: the lists' "##" rules, as CSS that hides what they select.
//
// CID runs this function in each page's main frame before any of the page's scripts
// (src/renderer.cpp, which embeds this file). ask(json) puts a question to CID; the
// function returned gets its answers. CID holds the rules and answers with those that
// apply: first the site's own (and the few generic ones every page gets), then, as the
// page is built, the generic ones for the classes and ids that appear in it. Most of the
// ~30000 generic rules need a class or id that a given page never has: they never reach
// it. ask is passed in, never put where the page could find it.
(function (ask) {
    'use strict';
    if (!/^https?:$/.test(location.protocol))
        return null;
    const host = location.hostname;
    // What this uses, as it is before the page can change it.
    const stringify = JSON.stringify;
    const Sheet = CSSStyleSheet;
    const Observer = MutationObserver;
    const query = Element.prototype.querySelectorAll;
    const later = setTimeout;
    const sheets = Object.getOwnPropertyDescriptor(Document.prototype, 'adoptedStyleSheets');
    let observer = null;
    let stopped = false;

    // An answer: rules to add, as a style sheet of their own (not in the page's DOM), or
    // that there will be none (ad blocker off, or a site without element hiding).
    const apply = (css, stop, forHost) => {
        if (forHost !== host)
            return; // for the page that was here before
        if (css) {
            const sheet = new Sheet();
            sheet.replaceSync(css);
            sheets.set.call(document, [...sheets.get.call(document), sheet]);
        }
        if (stop) {
            stopped = true;
            if (observer)
                observer.disconnect();
        }
    };

    ask(stringify({ host, page: true }));

    const MAX_TOKENS = 50000; // a page that makes up names without end gets no more
    const seen = new Set();
    let queue = [];
    let timer = 0;
    const flush = () => {
        timer = 0;
        if (!queue.length || stopped)
            return;
        ask(stringify({ host, tokens: queue }));
        queue = [];
    };
    const note = (token) => {
        if (!seen.has(token) && seen.size < MAX_TOKENS) {
            seen.add(token);
            queue.push(token);
        }
    };
    const visit = (el) => {
        if (el.id)
            note('#' + el.id);
        const classes = el.classList;
        for (let i = 0; i < classes.length; i++)
            note('.' + classes[i]);
    };
    const scan = (node) => {
        if (node.nodeType !== 1) // elements only
            return;
        visit(node);
        for (const el of query.call(node, '[id],[class]'))
            visit(el);
    };

    const start = () => {
        if (stopped || !document.documentElement)
            return;
        scan(document.documentElement);
        flush();
        observer = new Observer((records) => {
            for (const r of records) {
                if (r.type === 'attributes')
                    visit(r.target);
                else
                    r.addedNodes.forEach(scan);
            }
            if (queue.length && !timer)
                timer = later(flush, 50); // changes come in bursts: one question each
        });
        observer.observe(document.documentElement, {
            childList: true, subtree: true, attributes: true, attributeFilter: ['id', 'class'],
        });
    };
    if (document.readyState === 'loading')
        document.addEventListener('DOMContentLoaded', start, { once: true });
    else
        start();
    return apply;
})
