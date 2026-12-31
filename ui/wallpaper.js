// Original miniature desktop scenes. Render once at startup, re-use as textures.
const W=1920, H=1080, PI=Math.PI;
function randomSequence(seed){
  return ()=>((seed=Math.imul(seed,1664525)+1013904223>>>0)/4294967296);
}
function surface(width=W,height=H){
  const c=document.createElement('canvas');
  c.width=width;c.height=height;
  return c.getContext("2d",{willReadFrequently:true});
}
function colors(g,pairs){
  for(const [offset,color] of pairs)g.addColorStop(offset,color);
  return g;
}
function vertical(c,from,to,pairs){return colors(c.createLinearGradient(0,from,0,to),pairs)}
function tint(c,x,y,r,rgb,alpha){
  const gradient=c.createRadialGradient(x,y,0,x,y,r);
  gradient.addColorStop(0,'rgba('+rgb+','+alpha+')');
  gradient.addColorStop(1,'rgba('+rgb+',0)');
  c.fillStyle=gradient;c.fillRect(x-r,y-r,2*r,2*r);
}
function grain(c,scale){
  const r=randomSequence(392),pixels=c.getImageData(0,0,W,H),d=pixels.data;
  for(let i=0;i<d.length;i+=4){
    const a=(r()+r()-1)*scale;
    d[i]+=a;d[i+1]+=a;d[i+2]+=a;
  }
  c.putImageData(pixels,0,0);
}
function sail(c,x,y,size){
  c.save(); c.translate(x,y);c.scale(size,size);
  c.fillStyle='#303755';
  c.fill(new Path2D("M-37 -7 L35 -7 L23 0 L-25 0Z"));
  c.strokeStyle='#824f4a';c.lineWidth=1.7;
  c.beginPath();c.moveTo(-3,-5);c.lineTo(-3,-91);c.stroke();
  c.fillStyle='#fff6dd';c.fill(new Path2D("M0 -90 L0 -13 L30 -13 Q4 -53 0 -90"));
  c.fillStyle='#ffe2bd';c.fill(new Path2D("M-7 -77 L-7 -15 L-32 -13Z"));
  c.globalAlpha=.35;c.fillStyle='#ffe2bd';
  for(let i=1;i<11;i++)c.fillRect(-28+i*2+Math.sin(i)*6,i*4,51-4*i,2.2);
  c.restore();
}
function flock(c,x,y,t){
  c.save();c.lineCap='round';c.lineWidth=1.9;c.strokeStyle='#403850';
  [[-16,2,1.1],[27,-14,.78],[55,20,.72],[-58,26,.59]].forEach(([dx,dy,s],i)=>{
    let h=Math.cos(t*11+i)*4-4;
    c.save();c.translate(x+dx,y+dy+Math.sin(t*13+i)*2);c.scale(s,s);
    c.beginPath();c.moveTo(-12,h);c.quadraticCurveTo(-5,-5,0,1.5);c.quadraticCurveTo(4,-4,11,h+1);c.stroke();c.restore();
  });
  c.restore();
}
function coastline(){
  const c=surface(),r=randomSequence(43);
  const sky=vertical(c,0,656,[[0,'#5a82ba'],[.36,'#96b4dc'],[.62,'#f2c5b8'],[.83,'#ffa987'],[1,'#f68464']]);
  c.fillStyle=sky;c.fillRect(0,0,W,656);
  tint(c,1460,485,760,'255,212,167',.79);
  tint(c,130,40,700,'105,114,186',.32);
  for (let i=0;i<75;i++){
    let x=r()*2000,y=125+r()*385,ww=r()*240+18;
    c.save();c.translate(x,y);c.scale(1,.004+.018*r());
    tint(c,0,0,ww,'255,235,209',r()*.36);
    c.restore();
  }
  const sx=1445,sy=437;
  tint(c,sx,sy,258,'255,210,146',.75);
  tint(c,sx,sy,102,'255,229,177',.82);
  c.fillStyle="#fff7d3";c.beginPath();c.arc(sx,sy,41,0,2*PI);c.fill();
  function jagged(a,b,h){
    let pts=[a];
    function sub([x,y],[x2,y2],v){
      if(x2-x<1.9){pts.push([x2,y2]);return}
      let m=[(x+x2)/2,(y+y2)/2+(r()-.5)*v];
      sub([x,y],m,v*.64);sub(m,[x2,y2],v*.64);
    }
    sub(a,b,h);return pts;
  }
  function tree(x,y,height,color){
    c.fillStyle=color;
    let w=height*(.09+r()*.1),bot=y+height*.08;
    c.beginPath();c.moveTo(x,bot-height);
    for(let dir of [1,-1]){
      for(let j=0;j<23;j++){
        const f=(dir>0?j:22-j)/23;
        const b=w*(.18+1.3*r())*Math.pow(f,.78);
        const ty=bot-height+f*height*.92;
        c.lineTo(x+dir*b,ty+b*.5);c.lineTo(x+dir*b*.25,ty+b*.17);
      }
      if(dir>0){c.lineTo(x+w*.07,bot);c.lineTo(x-w*.07,bot);}
    }
    c.fill();
  }
  function ridge(points,top,base,ymax,noise,trees=0,lit=null){
    let outline=[];
    for(let i=1;i<points.length;i++){
      let a=points[i-1],b=points[i];
      outline.push(...jagged(a,b,noise*Math.sqrt((b[0]-a[0])/240)));
    }
    c.save();
    c.beginPath();c.moveTo(points[0][0],ymax);
    for(const [x,y] of outline)c.lineTo(x,y);
    c.lineTo(points.at(-1)[0],ymax);c.closePath();
    let ymin=Math.min(...points.map(a=>a[1]));
    c.fillStyle=vertical(c,ymin,ymax,[[0,top],[1,base]]);
    c.fill();
    if(lit){
      c.save();c.clip();
      const g=c.createLinearGradient(0,0,W,0);
      g.addColorStop(0,'transparent');g.addColorStop(.74,lit);g.addColorStop(1,"transparent");
      c.fillStyle=g;c.fillRect(0,0,W,H);c.restore();
    }
    if(trees){
      for(const [x,y] of outline){
        if(r()<.5)tree(x,y+2,Math.max(3,(r()*.9+.1)*trees*(ymax-y)/(ymax-ymin)),top);
      }
    }
    c.restore();
  }
  ridge([[0,345],[270,380],[480,460],[870,520],[1040,493],[1170,501],[1250,474],[1340,533],[1515,524],[1615,508],[1800,435],[1920,444]],'#b885a3','#ffa07b',635,69,0,'#ffc38aab');
  ridge([[0,417],[347,492],[841,476],[1090,554],[1230,549],[1460,604],[1673,556],[1790,510],[1920,495]],'#ad76a3','#ea847a',645,46,0,'#ffa08bbb');
  c.fillStyle=vertical(c,622,H,[[0,"#ffbb98"],[.13,"#e4a4ac"],[.4,"#8d93bf"],[.72,"#506da9"],[1,"#274979"]]);
  c.fillRect(0,622,W,H-622);
  tint(c,sx,651,300,'255,191,140',.76);
  for(let i=0;i<4700;i++){
    const depth=r()**1.8,x=r()*W,y=622+depth*458;
    let fade=r()*.17;
    c.fillStyle=r()<.58?'rgba(255,219,198,'+fade+')':'rgba(67,60,120,'+fade+')';
    c.fillRect(x,y,r()*(22+depth*50),.6+depth*1.1);
  }
  for(let i=0;i<720;i++){
    const q=r()**1.76, y=622+q*325;
    let x=sx+(r()+r()-1)*(75+q*166);
    c.fillStyle="rgba(255,238,187,"+r()*(1-q)*.98+")";
    c.fillRect(x,y,2+r()*20,.75+q*1.7);
  }
  ridge([[0,320],[170,410],[295,431],[448,532],[697,567],[810,613],[970,626],[1010,642]],'#605d9b','#d0859b',642,49,0,'#ea8f9260');
  ridge([[1518,646],[1565,618],[1690,575],[1753,583],[1873,515],[1920,505]],'#845b8a','#be7494',646,52);
  ridge([[0,420],[265,520],[398,604],[605,651],[763,638],[881,679],[1192,696]],'#4f4e87','#8f6897',697,31,6);
  ridge([[1640,694],[1757,638],[1817,644],[1920,568]],'#474278','#845881',694,41,10);
  ridge([[0,471],[180,551],[326,651],[555,719],[768,753]],'#343d74','#62548a',753,26,20);
  ridge([[0,542],[128,610],[321,724],[596,813],[890,878]],'#232f62','#39437d',878,44,28);
  ridge([[1520,933],[1640,905],[1706,875],[1840,740],[1920,668]],'#273664','#3a3e72',934,42,24);
  ridge([[0,656],[184,760],[406,850],[549,922],[728,1010],[857,1080]],'#162754','#162557',1080,64,53);
  ridge([[1110,1080],[1348,1015],[1512,971],[1660,896],[1794,814],[1920,792]],'#13254e','#111f43',1080,46,42);
  for(let i=0;i<45;i++){
    const x=r()*355;
    tree(x,924+x*.47,(120+r()*226)*(1-x/572),'#101f41');
  }
  for(let i=0;i<32;i++){
    const x=r()*210;
    tree(W-x,999+x*.67,(80+r()*195)*(1-x/355),'#0c1b38');
  }
  ridge([[0,841],[204,906],[388,1021],[488,1080]],'#101f41','#0a172e',1080,35,12);
  ridge([[1546,1080],[1833,955],[1920,910]],'#0c1b38','#09142d',1080,22,16);
  flock(c,365,292,.1); sail(c,1400,798,.63);
  grain(c,12);
  return c.canvas;
}
function silk(){
  const c=surface();
  c.fillStyle=vertical(c,0,H,[[0,'#accffe'],[1,'#5049cc']]);c.fillRect(0,0,W,H);
  tint(c,1900,200,1350,'255,199,231',.95);tint(c,670,0,880,'204,240,255',1);
  function ribbon(d,x1,y1,x2,y2,stops){
    c.fillStyle=colors(c.createLinearGradient(x1,y1,x2,y2),stops);
    c.fill(new Path2D(d));
  }
  ribbon('M0 305 C516 715 605 106 1403 78 C1770 64 1875 111 1920 120 V1080H0Z',1100,122,1210,584,[[0,'#fff1ff'],[.1,'#dfc7ff'],[.5,'#887afa'],[1,'#324fe9']]);
  ribbon('M0 348 C590 988 1210 138 1920 121V1080H0Z',1540,175,1730,620,[[0,'#f4ddff'],[.19,'#b0a9fc'],[.68,'#4666ef'],[1,'#182881']]);
  ribbon('M0 40 C420 130 566 721 1193 825 Q1557 984 1920 963V1080H0Z',479,248,184,749,[[0,'#b1e6ff'],[.27,'#5298ff'],[.78,'#1848c2'],[1,'#101d6a']]);
  ribbon('M0 635 C650 722 843 831 1400 474 Q1730 281 1920 289V1080H0Z',1580,360,1710,931,[[0,'#8ca5ff'],[.37,'#263ac5'],[.77,'#13107b'],[1,'#040840']]);
  ribbon('M0 290 C695 565 570 1050 1635 691 Q1790 622 1920 606V1080H0Z',287,412,73,870,[[0,'#92cfff'],[.15,'#467eff'],[.43,'#3343da'],[.83,'#100e76'],[1,'#151365']]);
  ribbon('M0 914 C555 1036 679 652 1436 776 Q1675 831 1920 888 V1080H0Z',1082,694,1090,1100,[[0,'#4880ff'],[.35,'#1833ae'],[1,'#080835']]);
  tint(c,350,630,580,'76,144,255',.27);grain(c,9);return c.canvas;
}
const scenes = [coastline(),silk()];
const papers=scenes.map(s=>s.toDataURL("image/jpeg",.95));
