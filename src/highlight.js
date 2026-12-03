document.querySelectorAll('pre code[class*="language-"]').forEach(e => {
  const lang = [...e.classList].find(c => c.startsWith('language-')).slice(9);
  if (hljs.getLanguage(lang)) hljs.highlightElement(e);
});
