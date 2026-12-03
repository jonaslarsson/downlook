(async () => {
  mermaid.initialize({
    startOnLoad: false,
    securityLevel: 'strict',
    suppressErrorRendering: true,
    theme: matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'default',
  });
  let n = 0;
  for (const code of document.querySelectorAll('pre > code.language-mermaid')) {
    const pre = code.parentElement;
    try {
      const { svg } = await mermaid.render('mdv-mermaid-' + n++, code.textContent);
      const div = document.createElement('div');
      div.className = 'mermaid-diagram';
      div.innerHTML = svg;
      pre.replaceWith(div);
    } catch (e) {
      const msg = document.createElement('p');
      msg.className = 'mermaid-error';
      msg.textContent = 'This diagram could not be drawn: ' + (e && e.message || e);
      pre.after(msg);
    }
  }
})();
