const symbols={
  library:'M5 6.75h14A2.75 2.75 0 0 1 21.75 9.5v9A2.75 2.75 0 0 1 19 21.25H5A2.75 2.75 0 0 1 2.25 18.5v-9A2.75 2.75 0 0 1 5 6.75ZM6 3h12M10 11l5 3-5 3Z',
  settings:'M10.6 2h2.8l.6 2.3 2 .85 2.1-1.2 2 2L19 8l.8 2 2.2.6v2.8l-2.2.6-.8 2 1.1 2.05-2 2L16 18.85l-2 .85-.6 2.3h-2.8l-.6-2.3-2-.85-2.1 1.2-2-2L5 16l-.8-2-2.2-.6v-2.8l2.2-.6.8-2-1.1-2.05 2-2L8 5.15l2-.85ZM15.5 12a3.5 3.5 0 1 1-7 0 3.5 3.5 0 1 1 7 0',
  pencil:'M14.8 5.2l4 4m-16 12 1-5 13-13q1.3-1.3 2.6 0l1.4 1.4q1.3 1.3 0 2.6l-13 13Z',
  keyboard:'M4 5h16q2 0 2 2v10q0 2-2 2H4q-2 0-2-2V7q0-2 2-2ZM6 9h.2m3.8 0h.2m3.8 0h.2m3.8 0h.2M6 12h.2m3.8 0h.2m3.8 0h.2m3.8 0h.2M8 15.5h8',
  mouse:'M5.2 9a6.8 6.8 0 0 1 13.6 0v6a6.8 6.8 0 0 1-13.6 0ZM12 6.5V10',
  click:'M21.5 12a9.5 9.5 0 1 1-19 0 9.5 9.5 0 0 1 19 0Zm-5 0a4.5 4.5 0 1 1-9 0 4.5 4.5 0 0 1 9 0Z',
  brand:'M8 3H6a3 3 0 0 0-3 3v2m13-5h2a3 3 0 0 1 3 3v2M3 16v2a3 3 0 0 0 3 3h2m13-5v2a3 3 0 0 1-3 3h-2',
  full:'M4.5 3.8h15A2.3 2.3 0 0 1 21.8 6v9a2.3 2.3 0 0 1-2.3 2.3h-15a2.3 2.3 0 0 1-2.3-2.3V6a2.3 2.3 0 0 1 2.3-2.2ZM8.5 21h7M12 17.3V21',
  area:'M7 4H5a2 2 0 0 0-2 2v2m0 3v2m0 3v2a2 2 0 0 0 2 2h2m4 0h1M21 8V6a2 2 0 0 0-2-2h-2m-4 0h-2m4 17-4.1-10.2 10.2 4.1-4.6 1.6-1.5 4.5Zm1.5-4.5 4.8 4.8',
  volume:'M11.3 4.7 6 9H3.5c-.9 0-1.3.6-1.3 1.3v3.4c0 .8.4 1.3 1.3 1.3H6l5.3 4.3V4.7Zm4.2 3.6a5.3 5.3 0 0 1 0 7.4m3-10.4a9.5 9.5 0 0 1 0 13.4',
  muted:'M11.3 4.7 6 9H3.5c-.9 0-1.3.6-1.3 1.3v3.4c0 .8.4 1.3 1.3 1.3H6l5.3 4.3V4.7ZM16 9.5l5 5m0-5-5 5',
  mic:'M8.5 5.8a3.5 3.5 0 1 1 7 0v5.3a3.5 3.5 0 0 1-7 0ZM5 10.8a7 7 0 0 0 14 0M12 18v3.7M9 21.7h6',
  off:'M9 4a3.5 3.5 0 0 1 6.5 1.8v4.6m-7-2v3a3.5 3.5 0 0 0 5.8 2.7M5 11a7 7 0 0 0 12 4.8m2-4.8q0 1.1-.4 2M12 18v3.5M9 21.5h6M3 2.8l18 18',
  folder:'M2.2 7.5V6.2A2.2 2.2 0 0 1 4.4 4h4c1.8 0 2.3 2.5 4.1 2.5h7.1a2.2 2.2 0 0 1 2.2 2.2v9a2.3 2.3 0 0 1-2.2 2.3H4.4a2.2 2.2 0 0 1-2.2-2.3V7.5Zm.2 1.8h19',
  cut:'M9 6.1a3.2 3.2 0 1 1-6.4 0 3.2 3.2 0 0 1 6.4 0Zm0 11.8a3.2 3.2 0 1 1-6.4 0 3.2 3.2 0 0 1 6.4 0ZM8.2 8l12.9 11.4M8.2 16l13-11.5',
  close:'m5.2 5.2 13.6 13.6m0-13.6L5.2 18.8',min:'M4 12h16',
  right:'m9 5 7 7-7 7',back:'m15 5-7 7 7 7',check:'m4 12 5 5 11-11',
  grid:'M3.2 4.5q0-1.3 1.3-1.3h5q1.3 0 1.3 1.3v5q0 1.3-1.3 1.3h-5q-1.3 0-1.3-1.3ZM13.3 4.5q0-1.3 1.3-1.3h5q1.3 0 1.3 1.3v5q0 1.3-1.3 1.3h-5q-1.3 0-1.3-1.3ZM3.2 14.6q0-1.3 1.3-1.3h5q1.3 0 1.3 1.3v5q0 1.3-1.3 1.3h-5q-1.3 0-1.3-1.3ZM13.3 14.6q0-1.3 1.3-1.3h5q1.3 0 1.3 1.3v5q0 1.3-1.3 1.3h-5q-1.3 0-1.3-1.3Z',
  wallpaper:'M5 3.7h14A2.7 2.7 0 0 1 21.7 6.4v11.2a2.7 2.7 0 0 1-2.7 2.7H5a2.7 2.7 0 0 1-2.7-2.7V6.4A2.7 2.7 0 0 1 5 3.7ZM3 17l5-5 4.5 4.4 4.2-4.2 4.6 4.8M17 8.2a1.2 1.2 0 1 1-2.4 0 1.2 1.2 0 0 1 2.4 0Z',
  save:'M12 3v12m-5-5 5 5 5-5M4 15v3a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2v-3',
  leftFrame:'M6 5v14M19 5l-10 7 10 7z',rightFrame:'M18 5v14M5 5l10 7-10 7z',
  play:'M6 4.4q0-1.5 1.4-.7l13 7.5q1.4.8 0 1.6l-13 7.5Q6 21 6 19.6Z',
  pause:'M6 4h3.4v16H6ZM14.6 4H18v16h-3.4Z',
  video:'M5 4h14q2 0 2 2v12q0 2-2 2H5q-2 0-2-2V6q0-2 2-2ZM10 9l5 3-5 3Z',
  cursor:'M4 2 20 13l-7 .7 4.1 7-3.4 1.9-4.1-7L5 21Z',
  expand:'M9 4H4v5M15 4h5v5M4 15v5h5m11-5v5h-5',
  drag:'M9 5h.1M9 12h.1M9 19h.1M15 5h.1M15 12h.1M15 19h.1'
};
function icon(id,size=18,weight=1.8){
  const filled=['play','pause','cursor'].includes(id);
  return `<svg width="${size}" height="${size}" viewBox="0 0 24 24" aria-hidden="true" fill="${filled?'currentColor':'none'}" stroke="${id==='cursor'?'white':'currentColor'}" stroke-width="${weight}" stroke-linecap="round" stroke-linejoin="round"><path d="${symbols[id]}"/>${id==='brand'?'<circle fill="currentColor" cx="12" cy="12" r="4.7" stroke="none"/>':''}</svg>`;
}
const logo=`<span class="logo">${icon("brand",20,2.4)}</span>`;
const $=(q,o=document)=>o.querySelector(q);
const $$=(q,o=document)=>Array.from(o.querySelectorAll(q));
const esc=s=>String(s).replaceAll('&','&amp;').replaceAll('<','&lt;').replaceAll('>','&gt;').replaceAll('"','&quot;');
const clamp=(v,a,b)=>Math.min(b,Math.max(a,v));
const pad=v=>String(v).padStart(2,'0');
function button(action,contents,cls='',name='',attr=''){
  return `<button type="button" data-do="${action}" class="${cls}" ${name?'aria-label="'+esc(name)+'" title="'+esc(name)+'"':''} ${attr}>${contents}</button>`;
}
