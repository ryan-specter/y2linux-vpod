/* Which firmware is on the player? The address says it:
     ?firmware=repriseos | rockbox | ipod-classic | podbox | rockpod | iridium
     &installed=1   for somebody who comes straight from Innioasis Updater CE
   guide/ hands over to the guide of that firmware. A page that holds several firmwares shows the parts for this one.
   Every link inside the site takes the choice along, so nobody is asked twice. Nothing is stored.
   Without this script all parts stand on the page and the choices are ordinary links. */
(() => {
  const KIND = new Map([['repriseos', 'ipod'], ['ipod-classic', 'ipod'], ['rockbox', 'rockbox'], ['podbox', 'rockbox'], ['rockpod', 'rockbox'], ['iridium', 'both']]);
  /* data-page: "guide" for the guides, "parts" for a page with parts for several firmwares. data-own: the firmware it is about. */
  const me = document.currentScript, { page = '', own = '' } = me.dataset, site = new URL('..', me.src), root = document.documentElement;
  const query = new URLSearchParams(location.search), asked = (query.get('firmware') || '').toLowerCase(), fresh = query.get('installed') === '1';
  let now = KIND.has(asked) ? asked : own;

  if (page === 'guide' && now !== own) return location.replace(new URL(`guide/${now}/${fresh ? '?installed=1' : ''}${location.hash}`, site));
  if (page === 'guide' && own && fresh) root.dataset.installed = '';

  const part = () => { if (page === 'parts' && now) root.dataset.kind = KIND.get(now); };
  function show() {
    part();
    for (const a of document.querySelectorAll('.which a')) {
      if (page && a.dataset.firmware === now) a.setAttribute('aria-current', page === 'guide' ? 'page' : 'true'); else a.removeAttribute('aria-current');
    }
    if (now) for (const a of document.querySelectorAll('a[href]:not([href^="#"], [data-firmware])')) {
      const to = new URL(a.href);
      if (to.origin !== site.origin || !to.pathname.startsWith(site.pathname) || !to.pathname.endsWith('/')) continue;
      to.searchParams.set('firmware', now); a.href = to;
    }
  }
  part();   /* before the page is painted, so that nothing jumps */
  addEventListener('DOMContentLoaded', () => {
    show();
    /* An address may point at a part for another firmware. Then everything is shown. */
    const mark = location.hash.length > 1 && document.getElementById(decodeURIComponent(location.hash.slice(1)));
    const box = mark && mark.closest('[data-for]');
    if (box && getComputedStyle(box).display === 'none') { delete root.dataset.kind; mark.scrollIntoView(); }
    if (page !== 'parts') return;
    document.querySelector('.which').addEventListener('click', e => {
      const a = e.target.closest('a');
      if (!a || e.button || e.metaKey || e.ctrlKey || e.shiftKey || e.altKey) return;
      e.preventDefault(); now = a.dataset.firmware;
      history.replaceState(null, '', `?firmware=${now}`); show();
      document.querySelector('.which [role="status"]').textContent = `This page now shows ${a.textContent}.`;
    });
  });
})();
