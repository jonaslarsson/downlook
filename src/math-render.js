(() => {
  const draw = (tex, display, replace) => {
    const span = document.createElement(display ? 'div' : 'span');
    span.className = display ? 'math-display' : 'math-inline';
    try {
      temml.render(tex.trim(), span, { displayMode: display, throwOnError: true, trust: false });
    } catch (e) {
      span.classList.add('math-error');
      span.textContent = tex;
      span.title = 'This formula could not be drawn: ' + e.message;
    }
    replace.replaceWith(span);
  };
  document.querySelectorAll('x-equation').forEach(e =>
    draw(e.textContent, e.getAttribute('type') === 'display', e));
  document.querySelectorAll('pre > code.language-math').forEach(e => draw(e.textContent, true, e.parentElement));
})();
