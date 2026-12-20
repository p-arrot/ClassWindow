// Recreate the hand-drawn two-pane window mark without any build-time image libraries.
// Running "node make-icon.mjs" is only necessary when the artwork changes.
import {writeFileSync} from 'node:fs';
const sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256];
const header = Buffer.alloc(6 + sizes.length * 16);
header.writeUInt16LE(1,2);
header.writeUInt16LE(sizes.length,4);
let offset = header.length;
const images = sizes.map((size,index)=>{
  const bi = Buffer.alloc(40 + size*size*4 + Math.ceil(size/32)*4*size);
  bi.writeUInt32LE(40,0);
  bi.writeUInt32LE(size,4);
  bi.writeUInt32LE(size*2,8);
  bi.writeUInt16LE(1,12);
  bi.writeUInt16LE(32,14);
  bi.writeUInt32LE(size*size*4,20);
  const p = 6 + index*16;
  header[p] = header[p+1] = size%256;
  header.writeUInt16LE(1,p+4);
  header.writeUInt16LE(32,p+6);
  header.writeUInt32LE(bi.length,p+8);
  header.writeUInt32LE(offset,p+12);
  offset += bi.length;
  for (let y=0;y<size;y++) for (let x=0;x<size;x++) {
    let alpha=0,white=0;
    for(let u=0;u<8;u++) for(let v=0;v<8;v++) {
      const a=Math.abs((x+(u+.5)/8)*64/size-32), b=Math.abs((y+(v+.5)/8)*64/size-32);
      const inside=(w,h,r)=> Math.max(0,a-w+r)**2+Math.max(0,b-h+r)**2 < r*r;
      if (!inside(31,31,14))continue;
      alpha++;
      if (inside(19,16,4) && (!inside(16.5,13.5,2) || a<1.4)) white++;
    }
    const i=40+((size-1-y)*size+x)*4;
    const f=white/(alpha||1);
    bi[i]=255;
    bi[i+1]=Math.round(101+154*f);
    bi[i+2]=Math.round(14+241*f);
    bi[i+3]=Math.round(alpha*255/64);
  }
  return bi;
});
writeFileSync(new URL('./app.ico',import.meta.url),Buffer.concat([header,...images]));
