// Baku Psychoscript. Metres in the game's frame, +Y up and +Z toward the pitch.
await ba.session.reset({width:960,height:640,fps:24})
const {cos,sin,PI}=Math
const mint=0x66c7af, sea=0x166661, navy=0x133043, ink=0x0b1e31
const gold=0xffbc36, cream=0xffedc6, red=0xef593b, white=0xfff9e8
const xyz=[], rgba=[], faces=[], sizes=[]
const plus=(a,b,t=1)=>a.map((x,i)=>x+b[i]*t)
const cross=([a,b,c],[x,y,z])=>[b*z-c*y,c*x-a*z,a*y-b*x]
const unit=a=>a.map(x=>x/Math.hypot(...a))
function vertex([x,y,z],c){
    xyz.push(x,-z,y)
    for(const s of [16,8,0]) rgba.push((((c>>s)&255)/255)**2.2)
    rgba.push(1)
    return xyz.length/3-1
}
function face(ids){faces.push(...ids); sizes.push(ids.length)}
function loft(a,b,c){
    const p=a.map(v=>vertex(v,c)), q=b.map(v=>vertex(v,c))
    face(p.slice().reverse()); face(q)
    for(let i=0;i<p.length;i++){
        const j=(i+1)%p.length
        face([p[i],p[j],q[j],q[i]])
    }
}
function box(x,y,z,w,h,d,c){
    const ring=t=>[[-1,-1],[1,-1],[1,1],[-1,1]].map(([u,v])=>[x+w*u/2,y+h*v/2,z+t*d/2])
    loft(ring(-1),ring(1),c)
}
function tube(a,b,r,c,n=10,end=r){
    const w=unit(plus(b,a,-1)),u=unit(cross(w,Math.abs(w[1])>.95?[1,0,0]:[0,1,0])),v=cross(w,u)
    const ring=(p,s)=>Array.from({length:n},(_,i)=>{
        const t=i*2*PI/n
        return plus(plus(p,u,s*cos(t)),v,s*sin(t))
    })
    loft(ring(a,r),ring(b,end),c)
}
async function save(name,location,target){
    const mesh=D.meshes.new(name), ob=D.objects.new(name,mesh)
    C.collection.objects.link(ob)
    await bulk.mesh_upload({object:ob.name,positions:new Float32Array(xyz),face_sizes:new Int32Array(sizes),
        face_vertices:new Int32Array(faces),colors:new Float32Array(rgba),color_domain:"POINT"})
    xyz.length=rgba.length=faces.length=sizes.length=0
    C.scene.display.shading.color_type="VERTEX"
    const stats=await ba.export.glb({path:params.assets+"/"+name+".glb",objects:[name]})
    if(stats.degenerate_tris) throw new Error(name+" has degenerate triangles")
    await ba.session.save({path:params.out+"/"+name+".blend"})
    if(params.review){
        const [x,y,z]=location
        const views=[location,[-x,y,z*1.6],[0,y,z],[x*.42,y*.42,z*.75]].map(location=>({location,target}))
        await ba.render.contact_sheet({path:params.out+"/"+name+".png",preset:"workbench",views,tile_width:480,tile_height:320})
    }
    D.objects.remove(ob,{do_unlink:true})
    return stats.triangles
}
const report={}
for(const [name,team,shade] of [["home",0x226afb,0x13357b],["away",0xff641f,0xa12f19]]){
    // Tubular goal with wrap bands, net tensioners and recessed kickboard.
    for(const sign of [-1,1]){
        const x=sign*3.52
        tube([x,0,0],[x,3.46,0],.15,team,16)
        for(const h of [.09,.28,2.85,3.12,3.43])
            tube([x,h-.045,0],[x,h+.045,0],.157,h===.09?shade:white,16)
        tube([x,0,-2.4],[x,2.74,-2.4],.074,shade)
        tube([x,2.74,-2.4],[x,3.32,0],.064,team)
        tube([x,.08,-2.4],[x,.08,0],.085,team)
        box(x,.3,-1.2,.105,.48,2.4,shade)
        box(x,.56,-1.2,.13,.07,2.4,team)
        for(let i=1;i<9;i++){
            const t=i/9
            tube([x,.56,-2.4*t],[x,3.32-.58*t,-2.4*t],.016,cream,5)
        }
        for(let j=1;j<=8;j++){
            const h=j/9
            tube([x,.56+2.76*h,0],[x,.56+2.18*h,-2.4],.016,cream,5)
        }
    }
    tube([-3.55,3.32,0],[3.55,3.32,0],.147,team,16)
    tube([-3.55,2.74,-2.4],[3.55,2.74,-2.4],.075,team)
    for(const x of [-3.28,-3.11,-.18,0,.18,3.11,3.28])
        tube([x-.05,3.32,0],[x+.05,3.32,0],.153,white,16)
    box(0,.27,-2.43,7,.54,.16,shade)
    box(0,.55,-2.43,7,.08,.2,team)
    for(let i=1;i<26;i++){
        const x=7.04*(i/26-.5)
        tube([x,.54,-2.4],[x,2.74,-2.4],.019,white,5)
        tube([x,2.74,-2.4],[x,3.32,0],.015,cream,5)
    }
    for(let j=1;j<9;j++){
        const y=.56+2.18*j/9
        tube([-3.52,y,-2.4],[3.52,y,-2.4],.017,white,5)
        tube([-3.52,3.32-.58*j/9,-2.4*j/9],[3.52,3.32-.58*j/9,-2.4*j/9],.014,cream,5)
    }
    report[name]=await save(name,[6,-12,6],[0,1,1.6])
}
// Spun brass boost pickup with alternating cast ribs and a recessed turbine.
const disc=(y,h,r,c,end=r)=>tube([0,y,0],[0,y+h,0],r,c,40,end)
disc(0,.06,1.13,ink,1.1);disc(.06,.045,1.1,gold,1.02);disc(.105,.03,1.01,navy,.96)
disc(.135,.016,.71,ink);disc(.151,.017,.54,gold);disc(.168,.018,.44,sea)
disc(.186,.025,.23,cream,.19)
for(let i=0;i<16;i++){
    const t=i*PI/8
    const at=(s,a,h)=>[s*cos(a),h,s*sin(a)]
    tube(at(.77,t,.143),at(.963,t+.13,.143),.044,i%2?gold:cream,6)
    tube(at(.23,t,.19),at(.43,t+.31,.19),.023,mint,5)
}
report.pad=await save("pad",[1,-3.6,3],[0,0,0])
// Enamel boards with finials and the club's winged disc.
box(0,.69,-.25,3.8,1.38,.5,navy)
box(0,.83,.005,3.72,.99,.045,sea)
box(0,1.44,-.24,3.8,.12,.57,cream)
box(0,1.337,.024,3.8,.055,.055,gold)
box(0,.37,.026,3.8,.06,.055,mint)
for(const d of [-1,1]){
    box(d*1.84,.855,.038,.095,1.04,.08,navy)
    for(const h of [.47,1.24]) tube([d*1.84,h,.074],[d*1.84,h,.095],.031,gold,8)
    for(let i=0;i<3;i++){
        const y=1.01-i*.145
        box(d*(.91-i*.09),y,.043,1.02-i*.18,.083,.028,i===0?gold:cream)
    }
}
for(const [z,r,c] of [[.03,.382,navy],[.06,.333,gold],[.079,.271,sea],[.098,.196,cream]])
    tube([0,.85,z],[0,.85,z+.022],r,c,24)
report.board=await save("board",[2,-5,2],[0,0,.75])
// Alternate board with recessed flutes. The day and night sets share mounting points.
for(const [name,base,edge,line] of [["fluted",sea,cream,mint],["polar",0x306297,white,0xa2e2ef],["metro",0x241638,0xff459c,0x52fff9]]){
    box(0,.69,-.25,3.8,1.38,.5,base)
    box(0,1.44,-.24,3.8,.12,.57,edge)
    box(0,.39,.018,3.8,.052,.043,line)
    for(const sign of [-1,1]){
        box(sign*1.84,.855,.038,.095,1.04,.08,navy)
        for(const h of [.47,1.24]) tube([sign*1.84,h,.074],[sign*1.84,h,.095],.031,edge,8)
        for(let i=0;i<6;i++){
            const x=sign*(.16+.24*i)
            tube([x,.61,.008],[x+.16*sign,.88,.008],.042,i%3===0?edge:line,6)
            tube([x+.16*sign,.88,.008],[x,1.15,.008],.042,i%3===0?edge:line,6)
        }
    }
    report[name]=await save(name,[2,-5,2],[0,0,.75])
}
// A jetpack in chest space relative to the centre of the rig's second box.
// Twin exhausts meet the ribbon origins at +/- .11, -.22, -.26 in chest space.
box(0,0,.015,.29,.32,.115,navy)
box(0,.005,-.053,.165,.282,.06,cream)
box(0,.035,-.089,.113,.136,.025,ink)
for(let i=0;i<3;i++) box(0,.079-i*.043,-.105,.085,.018,.011,i===2?gold:mint)
for(const x of [-.11,.11]){
    const tank=(a,b,r,c,t=r)=>tube([x,a,-.04],[x,b,-.04],r,c,12,t)
    tank(-.145,.12,.074,sea)
    tank(.12,.166,.074,cream,.055)
    tank(.166,.176,.055,gold,.028)
    for(const y of [-.124,.085]) tank(y,y+.024,.077,gold)
    tank(-.19,-.145,.045,ink,.07)
    tank(-.245,-.19,.076,navy,.046)
    tank(-.25,-.23,.078,gold)
    tank(-.252,-.25,.059,red)
    tank(-.253,-.252,.04,ink)
    tube([x,.046,-.114],[x,-.07,-.114],.012,cream)
}
report.jetpack=await save("jetpack",[.54,.94,.2],[0,0,-.03])
// Planter with a rolled rim, boxwood, daisies and spikes of sea lavender.
box(0,.23,0,3.5,.46,.82,sea)
for(const y of [.065,.45]) box(0,y,0,3.57,.08,.89,y>.2?cream:navy)
for(let i=0;i<17;i++) box(.2*(i-8),.245,0,.14,.29,.84,mint)
box(0,.5,0,3.39,.055,.715,0x483625)
let seed=418
const rnd=()=>((seed=(1664525*seed+1013904223)>>>0)/4294967296)
for(let i=0;i<65;i++){
    const x=3.19*(rnd()-.5),z=.55*(rnd()-.5),y=.66+.22*rnd()
    tube([x,.52,z],[x,y,z],.132,i%2?0x266441:0x499055,6,.178)
    tube([x,y,z],[x,y+.11,z],.178,i%2?0x65963d:0x86b747,6,.046)
    const top=y+.09+.18*rnd()
    tube([x,y,z],[x,top,z],.012,sea,5)
    if(i%3===0){
        tube([x,top-.04,z],[x,top+.16,z],.059,0x8971d5,6,.015)
    }else{
        for(let j=0;j<5;j++){
            const t=j*2*PI/5
            tube([x,top,z],[x+.074*cos(t),top+.04,z+.074*sin(t)],.019,i%2?white:red,5,.035)
        }
        tube([x,top,z],[x,top+.05,z],.033,gold,6)
    }
}
report.border=await save("border",[2,-5,3],[0,0,.52])
// Rear balustrade and summer pennants behind the fourth terrace.
for(const sign of [-1,1]){
    const x=sign*4.55
    tube([x,0,0],[x,6.91,0],.103,navy,10,.071)
    for(const h of [3.5,4.26,6.5,6.8]) tube([x,h,0],[x,h+.09,0],.119,gold)
    tube([x,6.91,0],[x,7.06,0],.12,cream,8,.026)
}
for(const y of [3.57,4.29]) tube([-4.55,y,0],[4.55,y,0],.068,cream)
for(let j=-14;j<=14;j++){
    const x=j*.31
    tube([x,3.56,0],[x,4.28,0],.026,mint,6)
}
const line=x=>6.08+.033*x*x
for(let i=-7;i<7;i++){
    const x=i*.65
    tube([x,line(x),0],[x+.65,line(x+.65),0],.019,navy,5)
    const cloth=z=>[[x+.06,line(x+.06),z],[x+.34,line(x+.34)-.63,.11+z],[x+.59,line(x+.59),z]]
    loft(cloth(-.014),cloth(.014),[cream,gold,red,mint][(i+7)%4])
}
report.flags=await save("flags",[5,-13,6],[0,0,4])
// Fan-shaped steel brackets carry a striped canopy above the end terraces.
// The free edge stays behind the front row so the match camera sees the crowd.
for(const x of [-4.72,4.72]){
    tube([x,0,0],[x,6.16,0],.14,sea)
    for(const h of [3.5,5.1,6]) tube([x,h,0],[x,h+.12,0],.165,gold)
    tube([x,5.22,0],[x,6.64,2.39],.087,cream)
    tube([x,6,0],[x,6.94,3.65],.098,navy)
    for(let i=1;i<=4;i++){
        const z=i*.45
        tube([x,5.22+z*.59,z],[x,6+z*.258,z],.034,mint,6)
    }
}
for(const z of [0,1.85,3.65]) tube([-5,6+.258*z,z],[5,6+.258*z,z],.084,sea)
for(let i=0;i<20;i++){
    const x=-5+i*.5,c=i%2?cream:0x278479
    const band=z=>[[x,6.1+z*.258,z],[x+.5,6.1+z*.258,z],[x+.5,6.18+z*.258,z],[x,6.18+z*.258,z]]
    loft(band(-.45),band(3.72),c)
    box(x+.25,6.91,3.75,.5,.24,.056,c)
    tube([x,6.82,3.75],[x+.5,6.82,3.75],.061,c)
}
report.awning=await save("awning",[7,-17,7],[0,-1,3.8])
// Brass charge token with a lightning flash on both enamel faces.
// A milled rim and the bevel retain a glint even nearly edge-on.
for(const [a,b,r,t,c] of [[-.28,-.195,.91,1,gold],[-.195,.195,1,1,0xe07914],[.195,.28,1,.91,gold]]){
    tube([0,0,a],[0,0,b],r,c,24,t)
}
for(const side of [-1,1]){
    const ring=(a,b,r,c)=>tube([0,0,a*side],[0,0,b*side],r,c,24)
    ring(.28,.295,.86,0xffe27a)
    ring(.295,.309,.77,0xb34a09)
    ring(.309,.32,.68,0xffa310)
    const path=[[-.49,-.09],[-.06,-.09],[-.34,-.61],[.49,.09],[.10,.09],[.39,.58],[-.02,.58]]
    const layer=z=>path.map(([x,y])=>[x*side,y,side*z])
    loft(layer(.319),layer(.366),0xfff7ca)
}
for(let i=0;i<24;i++){
    const t=i*PI/12
    tube([cos(t),sin(t),-.15],[cos(t),sin(t),.15],.024,gold,5)
}
report.charge=await save("charge",[2,-3.5,1.1],[0,0,0])
return report
