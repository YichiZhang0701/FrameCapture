// Bake the prototype's original paths and illustration into a small native
// sprite sheet. The distributed app doesn't run Chromium, Node or JavaScript.
// Optional regeneration only: NODE_PATH=<.../node_modules> node ui/native-art.cjs
const {chromium}=require('playwright'), fs=require('node:fs'), path=require('node:path');
(async()=>{
  const browser=await chromium.launch({channel:'chrome',headless:true});
  try {
    const p=await browser.newPage();
    for (const file of ['wallpaper.js','icons.js']) await p.addScriptTag({path:path.join(__dirname,file)});
    const {art,ico}=await p.evaluate(()=>{
      const sheet=surface(1152,576), g=sheet;
      const png=c=>c.canvas.toDataURL('image/png').split(',')[1];
      function logo(c,w) {
        c.save(); c.scale(w/28,w/28);
        const gr=c.createLinearGradient(4,0,22,28);
        gr.addColorStop(0,'#ff804b');gr.addColorStop(.5,'#ff3a44');gr.addColorStop(1,'#f3163f');
        c.fillStyle=gr;c.beginPath();c.roundRect(0,0,28,28,7.6);c.fill();
        c.translate(4,4);c.scale(20/24,20/24);
        c.strokeStyle='#fff';c.lineWidth=2.15;c.lineCap='round';c.stroke(new Path2D(symbols.brand));
        c.fillStyle='#fff';c.beginPath();c.arc(12,12,4,0,Math.PI*2);c.fill();
        c.restore();
      }
      logo(sheet,112);
      function round(x,y,w,h,r,color){
        g.fillStyle=color;g.beginPath();g.roundRect(x,y,w,h,r);g.fill();
      }
      function scene(x,y,w,h,r) {
        g.save();g.beginPath();g.roundRect(x,y,w,h,r);g.clip();
        g.imageSmoothingQuality='high';g.drawImage(scenes[0],x,y,w,h);g.restore();
      }
      for(const region of [false,true]){
        g.save();g.translate(region?512:128,0);g.scale(3,3);
        g.shadowColor='#0c173848';g.shadowBlur=24;g.shadowOffsetY=11;
        if(!region) {
          const grad=g.createLinearGradient(0,62,0,74);
          grad.addColorStop(0,'#636e7c');grad.addColorStop(.55,'#9aa3b0');grad.addColorStop(1,'#e3e6ed');
          round(53,51,20,23,2,grad);round(47,73,32,2,1,'#969fab');
          round(17,10,92,55,6,'#151b27');
          g.shadowColor='transparent';scene(19.5,12.5,87,50,3.7);
        } else {
          round(18,14,90,54,6,'#112043');g.shadowColor='transparent';
          scene(18,14,90,54,6);
          for(const box of [[18,14,90,9,5],[18,23,14,36,1],[94,23,14,36,1],[18,59,90,9,5]]) round(...box,'#13203c5a');
          g.strokeStyle='#fff';g.lineWidth=1;g.setLineDash([3,2]);g.strokeRect(32.5,23.5,62,36);
          g.setLineDash([]);
          for(const x of [32,94]) for(const y of [23,59])round(x-2.7,y-2.7,5.4,5.4,1.6,'#fff');
          g.shadowColor='#10172999';g.shadowBlur=7;g.shadowOffsetY=3;
          g.fillStyle='#181d26';g.lineWidth=1.5;g.lineJoin='round';
          const pointer=new Path2D('M86 51 L88 71 L92 66 L96 73 L100 71 L95 64 L102 63 Z');
          g.fill(pointer);g.stroke(pointer);
        }
        g.restore();
      }
      const names=['settings','min','close','check','volume','muted','mic','off','folder','pencil','keyboard','mouse',
                   'click','right','back','play','full','area','cut','library','reveal'];
      symbols.play='M7 4.8q0-1 1-.4l12 7q1 .6 0 1.2l-12 7q-1 .6-1-.4Z';
      symbols.reveal='M10 4H5q-2 0-2 2v13q0 2 2 2h13q2 0 2-2v-5M13 3h8v8M21 3L10 14';
      for(let j=0;j<3;j++) for(const [i,name] of names.entries()) {
        g.save();g.translate(i*54,264+j*54);g.scale(54/24,54/24);
        g.strokeStyle=['#626570','#0379fa','#fff'][j];g.lineWidth=1.7;
        g.lineJoin='round';g.lineCap='round';g.stroke(new Path2D(symbols[name]));
        g.restore();
      }
      return {art:png(g),ico:[16,20,24,32,40,48,64,128,256].map(w=>{const c=surface(w,w);logo(c,w);return [w,png(c)]})};
    });
    const out=path.resolve(__dirname,'../native');
    fs.writeFileSync(path.join(out,'art.png'),Buffer.from(art,'base64'));
    const bytes=Buffer.alloc(6+ico.length*16),files=[bytes];
    bytes.writeUInt16LE(1,2);bytes.writeUInt16LE(ico.length,4);let offset=bytes.length;
    ico.forEach(([w,data],i)=>{
      const start=6+i*16,b=Buffer.from(data,'base64');files.push(b);
      bytes[start]=bytes[start+1]=w&255;
      bytes.writeUInt16LE(1,start+4);bytes.writeUInt16LE(32,start+6);
      bytes.writeUInt32LE(b.length,start+8);bytes.writeUInt32LE(offset,start+12);offset+=b.length;
    });
    fs.writeFileSync(path.join(out,'frame.ico'),Buffer.concat(files));
  }finally{await browser.close()}
})().catch(e=>{console.error(e);process.exitCode=1});
