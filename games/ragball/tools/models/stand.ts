// Run via ba script from the game root. Blender coordinates in metres, front at -Y.
// Each component has its own vertex colours, so the entire stand draws in one batch.
await ba.session.reset({width:1440, height:960, fps:24})
const {cos, sin, PI} = Math
const cream = 0xffedc6, mint = 0x64bda2, dark = 0x15494b, sea = 0x247571
const gold = 0xffbf55, slate = 0x233846, glass = 0x346477, glint = 0x5c999e
const clay = 0xc6583f, tile = 0xe27a52, red = 0xe34639, brick = 0x9b4536
const positions = [], colors = [], sizes = [], faces = []
let turn = 0
function point([x,y,z], tint) {
    const i = positions.length/3
    positions.push(cos(turn)*x - sin(turn)*y, sin(turn)*x + cos(turn)*y, z)
    for (const n of [16,8,0]) colors.push((((tint >> n) & 255)/255)**2.2)
    colors.push(1)
    return i
}
// Adjacent canvas strips share a seam. Remove both internal caps at each join
// while retaining the colour discontinuity between the outward-facing panels.
const panels = new Map()
function face(v) {
    const key=v.map(i=>positions.slice(3*i,3*i+3).map(Math.fround).join()).sort().join('|')
    if(panels.has(key)) panels.delete(key)
    else panels.set(key,v)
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
// The brick plinth and painted weatherboarding return around the building.
box(dark,0,-2.89,.088,15.56,.94,.176)
box(cream,0,-2.89,.187,15.61,.97,.062)
box(slate,0,-3.503,.055,3.74,.348,.11)
box(brick,0,0,.38,15.36,5.18,.76)
box(cream,0,0,.75,15.55,5.28,.16)
box(sea,0,0,2.06,15.2,5,2.52)
box(mint,0,0,5.27,15.2,5,3.93)
for(const [z,w,d,h,c] of [[3.27,15.9,6,.25,dark],[3.48,16.07,6.15,.17,cream],
    [3.62,16,6.08,.14,sea],[7.01,15.65,5.6,.25,dark],[7.18,16,5.99,.14,cream]]) {
    box(c,0,0,z,w,d,h)
}
function sash(x,y,z,w,h) {
    box(dark,x,y,z,w+.19,.15,h+.22)
    box(cream,x,y-.075,z,w+.09,.11,h+.13)
    box(glass,x,y-.14,z,w,.04,h)
    box(glint,x,y-.17,z+h*.28,w,.03,h*.41)
    box(cream,x,y-.19,z,.056,.06,h)
    box(cream,x,y-.18,z+h*.085,w,.059,.055)
    box(cream,x,y-.14,z-h/2-.06,w+.29,.27,.11)
}
for(const a of [0,PI,PI/2,-PI/2]) {
    turn = a
    const side = Math.abs(a)===PI/2
    const y = side?-7.6:-2.5
    for(const x of side?[-1.21,1.21]:[-6.57,-4.7,-2.83,2.83,4.7,6.57]) {
        sash(x,y,1.94,1.11,1.66)
        sash(x,y,5.36,1.32,2.16)
    }
    if(a===PI) {
        for(const x of [-.94,.94]) {
            sash(x,y,1.94,1.11,1.66)
            sash(x,y,5.36,1.32,2.16)
        }
    }
}
turn = 0
// Ground floor ticket hall, upstairs press box, and the projecting clock base.
box(dark,0,-1.3,3.6,3.85,3.17,7.2)
for(const s of [-1,1]) {
    box(sea,s*.78,-2.91,1.53,1.46,.18,2.94)
    sash(s*.78,-3,1.92,1,1.52)
    box(dark,s*.78,-3.035,.64,1.02,.06,.61)
    box(gold,s*.25,-3.178,1,.08,.089,.38)
    // Pair of brass carriage lamps either side of the entry.
    box(dark,s*1.82,-3.343,2.21,.116,.343,.068)
    const lantern = [[1.96,.045],[2.06,.139],[2.3,.18],[2.4,.043]]
    lathe(gold,s*1.82,-3.527,lantern)
    lathe(cream,s*1.82,-3.527,[[2.074,.153],[2.287,.188]])
    lathe(dark,s*1.82,-3.527,[[2.305,.198],[2.409,.069],[2.472,.022]])
    sash(s*.82,-2.9,5.64,1.21,1.75)
    for(const x of [1.82,3.76,5.64,7.52]) {
        const y = x===1.82?-3.18:-2.96
        box(dark,s*x,y,3.54,.19,.22,7.08)
        box(cream,s*x,y-.09,3.58,.128,.12,6.97)
        for(const z of [.43,3.94,6.73]) {
            box(sea,s*x,y,z,.315,.33,.49)
            box(cream,s*x,y,z+.22,.366,.39,.095)
            box(gold,s*x,y,z-.23,.339,.37,.059)
        }
    }
    for(const x of [2.8,4.7,6.58]) {
        // Curved-looking, stepped knee braces set back from the columns.
        for(const t of [-1,1]) {
            stroke(mint,-2.94,s*x+t*.89,6.11,s*x+t*.23,6.91,.124,.11)
            stroke(cream,-2.94,s*x+t*.89,2.57,s*x+t*.31,3.17,.105,.09)
        }
    }
    // Balcony wrought iron, with diamond spandrels and a brass top rail.
    for(const z of [3.8,4.52]) box(dark,s*4.7,-3.03,z,5.66,.093,.094)
    box(gold,s*4.7,-3.04,4.59,5.68,.125,.057)
    for(let i=0;i<12;i++) {
        const x = s*(1.88+.47*i)
        box(sea,x,-3.03,4.16,.063,.082,.66)
        for(const t of [-1,1]) {
            stroke(cream,-3.044,x+s*.018,4.15,x+s*.235,4.15+t*.32,.043)
            stroke(cream,-3.044,x+s*.452,4.15,x+s*.235,4.15+t*.32,.043)
        }
    }
    // Individual canvas gores with a scalloped valance.
    for(let i=0;i<19;i++) {
        const x = s*(1.89+(i+.5)*.3)
        const c = i%2===0 ? red:cream
        loft(c,[-.02,.02].map(h=>[
            [x-.15,-3.51,2.72+h],[x+.15,-3.51,2.72+h],
            [x+.15,-2.86,3.17+h],[x-.15,-2.86,3.17+h]
        ]))
        loft(c,[-3.49,-3.535].map(y=>[
            [x-.15,y,2.73],[x-.15,y,2.59],[x-.095,y,2.52],
            [x,y,2.49],[x+.095,y,2.52],[x+.15,y,2.59],[x+.15,y,2.73]
        ]))
    }
}
// A deep hipped roof with a rolled ridge, courses of fired tile and copper gutters.
function hip(t) {
    return rect(0,0,7.29+t*1.86,16.46-4.6*t,6.48-6.28*t)
}
loft(clay,[rect(0,0,7.19,16.46,6.48),hip(0),hip(1)])
for(let i=0;i<10;i++) {
    const t=i/10+.006
    loft(i%3===1?0xce5d3c:tile,[hip(t),hip(t).map(([x,y,z])=>[x,y,z+.054]),hip(t+.045)])
}
box(brick,0,0,9.15,12.08,.27,.19)
box(tile,0,0,9.25,12.18,.19,.083)
for(const s of [-1,1]) {
    box(sea,0,s*3.22,7.22,16.59,.15,.152)
    box(cream,0,s*3.27,7.28,16.62,.105,.062)
    box(sea,s*8.19,0,7.22,.15,6.46,.152)
}
// Twin ridge dormers with fanlights and pierced-looking radiating timberwork.
for(const s of [-1,1]) {
    const x = s*5.15
    loft(mint,[-.04,-3.13].map(y=>[
        [x-1.57,y,7.31],[x+1.57,y,7.31],[x+1.57,y,7.93],[x,y,9.27],[x-1.57,y,7.93]
    ]))
    box(dark,x,-3.15,7.52,3.2,.18,.46)
    for(let i=-3;i<=3;i++) box(glint,x+i*.414,-3.25,7.54,.344,.059,.25)
    box(cream,x,-3.22,7.79,3.37,.21,.116)
    for(const u of [-1,1]) {
        stroke(brick,-1.6,x+u*1.84,7.74,x,9.31,.23,3.52)
        stroke(cream,-3.39,x+u*1.84,7.74,x,9.31,.185,.151)
        stroke(sea,-3.43,x+u*1.87,7.86,x,9.45,.115,.13)
        for(let i=1;i<4;i++) {
            const d=i*.343
            stroke(cream,-3.18,x,7.82,x+u*d,9.27-.86*d,.065,.08)
        }
    }
    dial(sea,x,-3.22,8.16,.412,.129,20)
    dial(gold,x,-3.32,8.16,.327,.09,20)
    dial(slate,x,-3.38,8.16,.264,.06,20)
    for(const z of [8.04,8.16,8.28]) box(mint,x,-3.425,z,.4,.052,.041)
    lathe(cream,x,-3.32,[[8.9,.046],[9.55,.082],[9.83,.022]])
    lathe(gold,x,-3.32,[[9.44,.049],[9.53,.132],[9.6,.093],[9.68,.029]])
}
// The sign is made from painted brass strips, including the custom alphabet.
const alphabet = {
    M:['00 04 22 44 40'], E:['40 00 04 44','02 32'], A:['00 14 34 40','12 32'],
    D:['00 04 34 43 41 30 00'], O:['10 01 03 14 34 43 41 30 10'], W:['04 00 22 40 44'],
    P:['00 04 34 43 42 32 02'], R:['00 04 34 43 42 32 02','22 40'], K:['00 04','44 02 40']
}
box(cream,0,-3.27,4.1,5.39,.27,1.04)
box(gold,0,-3.433,4.1,5.32,.071,.956)
box(dark,0,-3.493,4.1,5.23,.064,.87)
for(const [i,ch] of [...'MEADOW PARK'].entries()) {
    for(const line of alphabet[ch]||[]) {
        const path=line.split(' ').map(pair=>[(i-5)*.447+(Number(pair[0])-2)*.073,3.878+Number(pair[1])*.111])
        for(let j=1;j<path.length;j++) {
            const [x,z]=path[j-1], [X,Z]=path[j]
            stroke(cream,-3.553,x,z,X,Z,.067,.061)
        }
    }
}
for(const s of [-1,1]) {
    dial(gold,s*2.51,-3.55,4.1,.055,.057,8)
    for(let i=0;i<4;i++) {
        const x=s*(.267+i*.485)
        box(sea,x,-3.22,3.04,.466,.9,.122)
        box(i%2?cream:gold,x,-3.68,3,.464,.065,.17)
    }
}
// Clock tower. A flared copper roof springs from a square drum to the cupola.
box(sea,0,-.95,9.01,3.98,4.08,3.74)
for(const [z,w,d,h,c] of [[7.38,4.54,4.6,.17,gold],[7.55,4.31,4.36,.221,dark],
    [7.69,4.21,4.26,.088,cream],[10.61,4.27,4.35,.15,dark],[10.74,4.53,4.6,.12,cream],
    [10.83,4.69,4.75,.085,gold]]) box(c,0,-.95,z,w,d,h)
for(const s of [-1,1]) {
    box(cream,s*1.81,-1,9.13,.199,4.26,2.88)
    box(mint,s*1.81,-3.139,9.13,.087,.073,2.68)
    for(const t of [-1,1]) {
        box(gold,s*1.81,-3.12,9.13+t*1.24,.323,.243,.112)
        stroke(mint,-3.052,s*1.55,9.13+t*.67,s*.86,9.13+t*1.31,.15)
    }
    turn = s*PI/2
    for(const x of [-.94,0,.94]) sash(-s*.95+x,-1.99,9.64,.594,1.04)
    turn=0
}
for(const [y,r,d,c] of [[-3.108,1.517,.246,dark],[-3.233,1.424,.123,gold],
    [-3.324,1.342,.092,slate],[-3.387,1.198,.077,cream]]) dial(c,0,y,9.13,r,d,48)
for(let i=0;i<60;i++) {
    const a = 2*PI*i/60
    const r = i%5?.999:.855
    stroke(slate,-3.44,r*sin(a),9.13+r*cos(a),1.112*sin(a),9.13+1.112*cos(a),i%5?.022:.079,.042)
    if(i%5===0) dial(gold,1.28*sin(a),-3.398,9.13+1.28*cos(a),.042,.049,8)
}
stroke(slate,-3.48,.133,9.052,-.6,9.49,.112,.075)
stroke(slate,-3.49,-.15,9.04,.818,9.625,.079,.081)
dial(red,0,-3.55,9.13,.135,.115,16)
dial(gold,0,-3.622,9.13,.06,.054,12)
const profile=[[10.87,4.82],[11.09,3.97],[11.57,2.84],[12.14,1.97],[12.26,1.72]]
loft(sea,profile.map(([z,w])=>rect(0,-.95,z,w,w)))
for(const a of [0,PI/2,PI,-PI/2]) {
    turn=a
    for(let i=-3;i<=3;i++) {
        loft(i%3===0?mint:0x489e89,profile.map(([z,w])=>
            rect(-.95*sin(a)+w*i*.153,-.95*cos(a)-w/2,z,.048,.091)))
    }
}
turn=0
function pennant(x,y,z,scale,c) {
    lathe(gold,x,y,[[z-.11*scale,.048*scale],[z,.116*scale],[z+.12*scale,.045*scale]])
    for(let i=0;i<12;i++) {
        const edge=t=>{
            const cx=x+2.32*t*scale
            const cy=y+.164*scale*sin(2*PI*t)
            const cz=z-scale*(.52-.12*sin(PI*(2.4*t-.3))+.14*t)
            const w=scale*(.394-.372*t)
            return [[cx,cy-.018,cz-w],[cx,cy+.018,cz-w],[cx,cy+.018,cz+w],[cx,cy-.018,cz+w]]
        }
        loft(i===2||i===3?cream:c,[edge(i/12),edge((i+1)/12)])
    }
}
lathe(dark,0,-.95,[[12.19,1.07],[12.38,1.07],[12.43,.808],[13.13,.808],[13.17,1.02]])
for(let i=0;i<8;i++) {
    const a=(.5+i)*PI/4
    lathe(cream,.81*cos(a),-.95+.81*sin(a),[[12.36,.072],[13.15,.072]])
}
for(let i=0;i<4;i++) lathe(sea,0,-.95,[[12.49+i*.145,.846],[12.57+i*.145,.791]])
lathe(gold,0,-.95,[[13.12,1.097],[13.24,1.097]])
lathe(sea,0,-.95,[[13.24,1.098],[13.34,.786],[13.57,.438],[13.92,.11],[13.99,.075]])
lathe(gold,0,-.95,[[13.85,.107],[14,.165],[14.17,.046],[15.03,.039]])
pennant(0,-.95,15.02,1,red)
for(const s of [-1,1]) {
    lathe(cream,s*7.38,-2.72,[[7.24,.086],[7.64,.056],[10.03,.035]])
    pennant(s*7.38,-2.72,10.03,.746,s<0?sea:red)
}
for(const v of panels.values()) {
    sizes.push(v.length)
    faces.push(...v)
}
const o=D.objects.new('Pavilion',D.meshes.new('Pavilion'))
C.scene.collection.objects.link(o)
await bulk.mesh_upload({object:o.name,positions:new Float32Array(positions),
    face_sizes:new Int32Array(sizes),face_vertices:new Int32Array(faces),
    colors:new Float32Array(colors),color_domain:'POINT'})
C.scene.render.engine='BLENDER_WORKBENCH'
C.scene.display.shading.color_type='VERTEX'
C.scene.display.shading.light='STUDIO'
C.scene.view_settings.view_transform='Standard'
C.view_layer.update()
const stats=await ba.export.glb({path:params.assets+'/pavilion.glb',objects:[o.name]})
await ba.session.save({path:params.out+'/pavilion.blend'})
if(params.review) await ba.render.contact_sheet({path:params.out+'/pavilion.png',tile_width:840,tile_height:680,cols:2,
    views:[
        {label:'Pitch',location:[2,-29,9],target:[0,0,7.25],lens:43},
        {label:'Cupola',location:[3,-13,12.9],target:[0,-2,10.7],lens:32},
        {label:'Return',location:[23,-19,14],target:[0,0,7.1],lens:42},
        {label:'Ticket office',location:[-4,-13,4.6],target:[0,-3,3.25],lens:34}
    ]})
return stats
