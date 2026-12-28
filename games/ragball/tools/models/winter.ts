// Run via ba script from the game root. Blender coordinates in metres, front at -Y.
await ba.session.reset({width:1440, height:960, fps:24})
const {cos, sin, PI} = Math
const positions = [], colors = [], sizes = [], faces = []
let turn = 0
function point([x,y,z], tint) {
    const i = positions.length/3
    positions.push(cos(turn)*x - sin(turn)*y, sin(turn)*x + cos(turn)*y, z)
    for (const n of [16,8,0]) colors.push((((tint >> n) & 255)/255)**2.2)
    colors.push(1)
    return i
}
// Rings are counterclockwise about the direction of travel.
function loft(tint, rings) {
    const ids = rings.map(r => r.map(p => point(p,tint)))
    face([...ids[0]].reverse())
    for(let j=1; j<ids.length; j++) {
        const a = ids[j-1], b = ids[j]
        for(let i=0;i<a.length;i++) {
            const k = (i+1)%a.length
            face([a[i],a[k],b[k],b[i]])
        }
    }
    face(ids[ids.length-1])
}
function rect(x,y,z,w,d) {
    return [[x-w/2,y-d/2,z],[x+w/2,y-d/2,z],[x+w/2,y+d/2,z],[x-w/2,y+d/2,z]]
}
function box(tint,x,y,z,w,d,h) {
    loft(tint,[rect(x,y,z-h/2,w,d), rect(x,y,z+h/2,w,d)])
}
function lathe(tint,x,y,rings,n=8) {
    loft(tint,rings.map(([z,r])=> Array.from({length:n},(_,i)=>{
        const a = (i+.5)*2*PI/n
        return [x+r*cos(a),y+r*sin(a),z]
    })))
}
function stroke(tint, y, x,z, X,Z, width,depth=width) {
    const k = width/Math.hypot(Z-z,X-x)/2
    const a = (Z-z)*k, b = (x-X)*k
    x+=b*.68
    z-=a*.68
    X-=b*.68
    Z+=a*.68
    loft(tint,[y+depth/2,y-depth/2].map(d=>[
        [x+a,d,z+b],[X+a,d,Z+b],[X-a,d,Z-b],[x-a,d,z-b]
    ]))
}
function dial(tint,x,y,z,r,depth,n=32) {
    loft(tint,[y+depth/2,y-depth/2].map(d=>Array.from({length:n},(_,i)=>{
        const a = 2*PI*i/n
        return [x+r*cos(a),d,z+r*sin(a)]
    })))
}
function face(v) {
    sizes.push(v.length)
    faces.push(...v)
}
let seed=4181
function random() {
    seed=(seed*16807)%2147483647
    return seed/2147483647
}
async function model(name,views) {
    const o=D.objects.new(name,D.meshes.new(name))
    C.scene.collection.objects.link(o)
    await bulk.mesh_upload({object:o.name,positions:new Float32Array(positions),
        face_sizes:new Int32Array(sizes),face_vertices:new Int32Array(faces),
        colors:new Float32Array(colors),color_domain:'POINT'})
    positions.length=colors.length=faces.length=sizes.length=0
    C.scene.render.engine='BLENDER_WORKBENCH'
    C.scene.display.shading.color_type='VERTEX'
    C.scene.view_settings.view_transform='Standard'
    C.view_layer.update()
    const stats=await ba.export.glb({path:params.assets+'/'+name+'.glb',objects:[name]})
    if(params.review) await ba.render.contact_sheet({path:params.out+'/'+name+'.png',
        isolate:[name],tile_width:740,tile_height:560,cols:2,
        views:views.map(([label,location,target,lens])=>({label,location,target,lens}))})
    return stats
}
const snow=0xeffaff, ice=0xb2d3eb, stone=0x6d7a91, shadow=0x29334a
const spruce=0x146574, wine=0x902f3b, red=0xe34931, wood=0x934634, beam=0x572e30
const amber=0xf89a4c, brass=0xffc376, lit=0xffecad, ivory=0xfff5dd
function facade(c,y,d,path) {
    loft(c,[y+d/2,y-d/2].map(v=>path.map(([x,z])=>[x,v,z])))
}
function windowBay(x,y,z,w,h) {
    box(beam,x,y,z,w+.33,.25,h+.35)
    box(brass,x,y-.14,z,w+.12,.11,h+.15)
    box(random()<.5?amber:0xffb959,x,y-.206,z,w,.053,h)
    box(lit,x,y-.243,z+.23*h,w,.049,h*.398)
    box(beam,x,y-.259,z,.086,.084,h+.1)
    box(wood,x,y-.26,z+.07*h,w+.1,.062,.079)
    box(snow,x,y-.212,z-h/2-.085,w+.33,.32,.128)
}
// A folded cap made of cross sections. Raised lips overhang the darker roof boards.
function chalet(x,w,d,eave,peak) {
    const front=-d/2
    const reach=w/2+.62, run=z=>eave+(peak-eave)*(1-Math.abs(z)/reach)
    facade(wood,0,d,[[x-w/2,0],[x+w/2,0],[x+w/2,run(w/2)],[x,peak],[x-w/2,run(w/2)]])
    box(stone,x,0,.45,w+.15,d+.18,.9)
    box(beam,x,0,3.63,w+.19,d+.24,.34)
    const roof=[]
    for(const s of [-1,1]) {
        const g=x+s*(w/2-.16)
        box(beam,g,front,3.59,.352,.42,7.18)
        box(stone,g,front,.92,.49,.51,1.84)
        stroke(beam,front-.14,g,eave-1.54,g-s*1.46,eave+.38,.22,.28)
        stroke(beam,0,x,peak,x+s*reach,eave,.39,d+1.2)
        stroke(red,front-.616,x,peak,x+s*reach,eave,.183,.116)
        // Snow-packed roof, with a bevelled edge along both gables.
        const cross=(u,rise,lip)=>{
            const a=x+u,b=run(u)+rise,r=d/2+.6+lip
            return [[a,-r+.054,b],[a,r-.054,b],[a,r,b+.119],
                [a,r-.095,b+.36],[a,r-.294,b+.44],[a,-r+.294,b+.44],
                [a,-r+.095,b+.36],[a,-r,b+.119]]
        }
        const sections=[cross(0,.22,.17)]
        for(let i=1;i<11;i++) sections.push(cross(s*i*reach/10,.169+.087*random(),.15+.075*random()))
        sections.push(cross(s*(reach+.15),.28,.09))
        if(s<0) roof.push(...sections.reverse())
        else roof.push(...sections.slice(1))
        for(let i=1;i<=11;i++) {
            const t=reach*i/11, a=x+s*t,b=run(t)
            dial(i%3===0?red:lit,a,front-.715,b-.124,.073,.13,8)
            if(i>7||random()<.2) {
                const z=b+.29
                lathe(ice,a+.093*s,front-.739,[[z-.28-random()*.62,.012],[z,.085]],5)
            }
        }
    }
    loft(snow,roof)
    box(beam,x,front,eave+.044,w+.45,.488,.242)
}
for(const s of [-1,1]) {
    const x=s*6.94
    chalet(x,5.9,5.89,6.86,9.37)
    for(const u of [-1,1]) {
        for(const z of [2.15,5.22]) windowBay(x+u*1.29,-2.96,z,1.79,1.94)
        turn=s*PI/2
        for(const z of [2.15,5.22]) windowBay(u*1.38,-9.896,z,1.68,1.86)
        turn=0
        stroke(brass,-3.214,x,7.13,x+u*1.399,8.146,.127)
        stroke(wine,-3.21,x+u*1.69,7.08,x,8.657,.15)
    }
    dial(wine,x,-3.257,7.84,.721,.214)
    dial(brass,x,-3.41,7.84,.579,.105)
    dial(spruce,x,-3.498,7.84,.488,.079)
    for(let i=0;i<8;i++) {
        const a=i*PI/4
        stroke(ivory,-3.56,x,7.84,x+.398*cos(a),7.84+.398*sin(a),.067,.042)
    }
    box(beam,x,-3.365,3.58,5.83,1.18,.293)
    box(snow,x,-3.374,3.755,5.86,1.19,.099)
    for(let i=0;i<17;i++) {
        const a=x+(i-8)*.337
        box(i%4?wood:beam,a,-3.856,4.219,.186,.15,.929)
        box(wine,a,-3.856,4.437,.253,.175,.242)
    }
    box(beam,x,-3.861,4.72,5.88,.247,.153)
    box(snow,x,-3.862,4.847,5.93,.277,.123)
    // High flues with projecting masonry courses and a pair of ceramic pots.
    const h=s===1?11.47:10.61, a=s*5.479
    box(stone,a,1.37,h-1.79,1.274,1.37,3.58)
    for(let j=0;j<6;j++) box(j%3===1?shadow:0x9198a4,a,1.37,h-.423*j,1.321,1.421,.081)
    box(shadow,a,1.37,h,1.514,1.608,.218)
    box(snow,a,1.37,h+.18,1.64,1.694,.196)
    for(const v of [-1,1]) lathe(beam,a+.338*v,1.37,[[h+.188,.237],[h+.579,.23],[h+.643,.289],[h+.739,.289]])
}
chalet(0,8.12,7.12,7.823,12.551)
for(const s of [-1,1]) {
    windowBay(s*2.776,-3.58,2.03,1.334,2.119)
    box(beam,s*.827,-3.611,1.711,1.658,.27,3.422)
    windowBay(s*.828,-3.74,2.141,.952,1.88)
    box(brass,s*.258,-3.965,1.283,.084,.156,.566)
    for(let j=0;j<3;j++) windowBay((.5+j)*1.172*s,-3.59,5.326,.944,2.839)
    for(let j=0;j<4;j++) {
        const t=.139+j*.79,u=t+.648
        const panes=[[s*t,8],[s*u,8],[s*u,11.955-u*.987],[s*t,11.955-t*.987]]
        facade(j%2===0?amber:brass,-3.642,.111,s<0?panes.reverse():panes)
    }
    stroke(beam,-3.759,s*3.46,8.07,0,11.6,.189,.204)
}
box(stone,0,-3.968,.103,4.238,.717,.206)
box(ice,0,-4.375,.054,4.68,.56,.108)
// Enamel snow-star badge and hand set lodge lettering.
dial(shadow,0,-3.887,9.768,1.531,.357,40)
dial(brass,0,-4.089,9.768,1.439,.096,40)
dial(red,0,-4.177,9.768,1.347,.102,40)
for(let i=0;i<6;i++) {
    const a=PI*i/3+PI/2
    stroke(ivory,-4.259,0,9.768,1.134*cos(a),9.768+1.134*sin(a),.121,.087)
    for(const s of [-1,1]) {
        const b=a+s*.386
        stroke(ivory,-4.262,.587*cos(a),9.768+.587*sin(a),.991*cos(b),9.768+.991*sin(b),.115,.074)
    }
}
const letters={
    F:['00 04 44','02 32'],R:['00 04 34 43 42 32 02','22 40'],
    O:['10 01 03 14 34 43 41 30 10'],S:['44 14 03 02 42 41 30 00'],
    T:['04 44','24 20'],B:['00 04 34 43 32 02','32 41 30 00'],I:['04 44','24 20','00 40'],
    E:['40 00 04 44','02 32']
}
box(beam,0,-3.896,7.474,8.96,.43,1.471)
box(brass,0,-4.132,7.474,8.788,.093,1.32)
box(wine,0,-4.19,7.474,8.677,.078,1.224)
box(snow,0,-3.979,8.238,9.014,.525,.127)
for(const [i,c] of [...'FROSTBITE'].entries()) {
    for(const line of letters[c]) {
        const p=line.split(' ').map(d=>[(i-4)*.927+(Number(d[0])-2)*.142,7.051+Number(d[1])*.213])
        for(let j=1;j<p.length;j++) stroke(ivory,-4.265,...p[j-1],...p[j],.127,.101)
    }
}
const lodge=await model('lodge',[
    ['Slope',[3,-32,9],[0,0,6.49],43],['Gables',[9,-16,11],[2,-3,9],33],
    ['Side',[-24,-27,15],[0,0,6],44],['Door',[3,-14,4],[0,-3,3.4],33]
])
// A wind-shaped fir. Layered branches bear individual load-dependent drifts,
// leaving the lower sprays and needle tips exposed against the white sky.
lathe(beam,0,0,[[0,.339],[.28,.272],[2,.224],[5,.126],[8.59,.043]],11)
lathe(ice,0,0,[[.012,.59],[.105,.486],[.236,.297]],9)
function fan(x,y,z,length,radius,drop,skew,c,load) {
    function needle(t,w,h,d) {
        const a=x+t*length, b=y+skew*t*t, k=z-drop*t*(1.5-.5*t)+d
        if(x>0) return [[a,b-w,k],[a,b+.19*w,k-h],[a,b+w,k],[a,b-w*.25,k+h*.72]]
        return [[a,b-w,k],[a,b-.7*w,k-h*.68],[a,b+.29*w,k-h],
            [a,b+w,k],[a,b+w*.41,k+h*.63],[a,b-w*.49,k+h*.72]]
    }
    if(x>0) {
        loft(c,[needle(0,radius*.23,radius*.27,0),needle(.53,radius,radius*.71,0),needle(1,.017,.021,.03)])
        if(load>0) loft(0xd6e8f5,[needle(.04,.071,.03,radius*.19),
            needle(.5,radius*.95,radius*.54,radius*.452),needle(.875,.063,.044,radius*.2)])
        return
    }
    loft(c,[needle(0,radius*.2,radius*.22,0),needle(.378,radius,radius*.66,0),
        needle(.751,radius*.699,radius*.41,0),needle(1,.014,.018,.03)])
    if(load>.08) {
        const k=radius*load
        loft(load>1?snow:0xd6e8f5,[
            needle(.025,.133*k,.131*k,.122*radius),needle(.38,k*.92,k*.63,radius*.451),
            needle(.682,k*.811,k*.625,radius*.378),needle(.87,k*.416,k*.465,radius*.182),
            needle(.932,k*.131,k*.219,radius*.106)])
    }
}
for(let j=0;j<11;j++) {
    const h=1.853+j*.639,q=1-j/12, n=9-Math.floor(j*.44)
    turn=.71*j
    lathe(j%2?0x164756:0x215a61,0,0,[[h-.574,.96*q],[h-.13,1.02*q],[h+.587,.46*q]],9)
    for(let k=0;k<n;k++) {
        turn=2*PI*(k+.064+random()*.239)/n+j*2.38
        const a=(2.62*q+.224)*(.795+random()*.333),z=h+random()*.231
        const sink=(.51+random()*.365)*q+.169, bend=(random()-.5)*.821*q
        const c=[0x164756,0x0c5960,0x176463,0x247775][Math.floor(random()*4)]
        fan(0,0,z,a,.477*q+.061,sink,bend,c,1.02+random()*.205)
        for(const s of [-1,1]) {
            const t=.295+random()*.153
            fan(t*a,bend*t*t,z-sink*t*(1.5-.5*t),a*(.286+random()*.299),.237*q+.051,
                sink*.707,s*(.462+random()*.291)*q+bend*.22,c,random()<.29?0:.882+random()*.281)
        }
    }
}
// The crown fills out between whorls with short, upright new growth.
for(let j=0;j<16;j++) {
    turn=j*2.39996
    const t=j/15
    fan(0,0,6.247+t*2.297,1.084-.63*t,.245-.101*t,.462-.245*t,.179*sin(j),0x1a635d,1.106)
}
turn=0
lathe(0x18646b,0,0,[[7.52,.199],[8.109,.279],[8.889,.04]])
lathe(snow,0,0,[[7.959,.21],[8.189,.313],[8.762,.147],[8.964,.033]])
const pine=await model('pine',[
    ['Treeline',[3,-16,5],[0,0,4.5],43],['Bough',[3,-5,4],[0,0,3],42],
    ['Silhouette',[-16,4,7],[0,0,4.5],45],['Base',[3,-7,1],[0,0,1.7],41]
])
D.objects.get('pine').location=[12,0,0]
await ba.session.save({path:params.out+'/winter.blend'})
return {lodge,pine}
