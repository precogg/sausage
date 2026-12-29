// Baku Psychoscript. Truncate the edges of an icosahedron, then inflate
// each leather panel separately. Radius one, scaled by the simulation.
await ba.session.reset({width:900,height:900,fps:24})
const dot = (a,b) => a.reduce((s,x,i) => s+x*b[i],0)
const mul = (a,k) => a.map(x => x*k)
const unit = a => mul(a,1/Math.sqrt(dot(a,a)))
const mix = (a,b,t) => a.map((x,i) => x+(b[i]-x)*t)
const cross = ([x,y,z],[a,b,c]) => [y*c-z*b,z*a-x*c,x*b-y*a]
const axes = []
const phi = (1+Math.sqrt(5))/2
for (const a of [-1,1]) for (const b of [-phi,phi])
    axes.push(unit([0,a,b]),unit([a,b,0]),unit([b,0,a]))
const adjacent = (a,b) => a!==b && dot(a,b)>0.4
const pos=[], faces=[], sizes=[], colors=[], uv=[]
const navy=[.009,.022,.057], blue=[.025,.086,.15], gold=[1,.51,.044]
const ivory=[.99,.956,.84], jade=[.025,.56,.49], seam=[.008,.012,.024]
const steps=6
function panel(axis, corners) {
    const u=unit(cross(axis,Math.abs(axis[2])>.9?[0,1,0]:[0,0,1]))
    const v=cross(axis,u)
    const angle = a => Math.atan2(dot(a,v),dot(a,u))
    corners.sort((a,b)=>angle(a)-angle(b))
    const dark=corners.length===5
    const base=dark?navy:ivory
    // Concentric piping and a rolled lip falling away to the shared seam.
    const profile=[
        [0,1,dark?gold:base],[.13,1,dark?gold:base],[.18,1,dark?blue:base],
        [.33,1,dark?blue:base],[.49,.999,base],[.67,.999,base],
        [.71,.999,dark?jade:base],[.76,.999,dark?jade:base],[.78,.999,base],
        [.84,.998,base],[.86,.998,dark?gold:base],[.905,.997,dark?gold:base],
        [.93,.995,base],[.956,.99,mul(base,.82)],[.98,.978,seam],[1,.973,seam]
    ]
    const n=corners.length*steps
    const first=pos.length/3
    for(let r=0;r<profile.length;r++){
        const [t,radius,color]=profile[r]
        for(let j=0;j<(r?n:1);j++){
            const side=Math.floor(j/steps)
            const edge=mix(corners[side],corners[(side+1)%corners.length],j%steps/steps)
            pos.push(...mul(unit(mix(axis,edge,t)),radius))
            colors.push(...color,1)
            if(!r) continue
            const a=first+1+(r-1)*n+j, b=a+1-(j===n-1?n:0)
            const x=j/steps, y=(j+1)/steps, prev=profile[r-1][0]
            if(r===1) {
                faces.push(first,a,b); sizes.push(3)
                uv.push((x+y)/2,0,x,t,y,t)
            } else {
                faces.push(a-n,a,b,b-n); sizes.push(4)
                uv.push(x,prev,x,t,y,t,y,prev)
            }
        }
    }
}
for(const a of axes){
    const near=axes.filter(b=>adjacent(a,b))
    panel(a,near.map(b=>unit(mix(a,b,1/3))))
    for(const b of near) for(const c of near){
        if(axes.indexOf(a)>=axes.indexOf(b)||axes.indexOf(b)>=axes.indexOf(c)||!adjacent(b,c)) continue
        const corners=[]
        for(const [x,y] of [[a,b],[b,c],[c,a]]) for(const t of [1/3,2/3]) corners.push(unit(mix(x,y,t)))
        panel(unit(mix(mix(a,b,.5),c,1/3)),corners)
    }
}
// A watertight ball shares the vertices along the bottoms of the grooves.
const shared=new Map(), indices=[], xyz=[], rgba=[]
for(let i=0;i<pos.length/3;i++){
    const p=pos.slice(3*i,3*i+3)
    const key=p.map(x=>Math.round(x*1e6)).join(",")
    if(!shared.has(key)){
        shared.set(key,xyz.length/3)
        xyz.push(...p); rgba.push(...colors.slice(4*i,4*i+4))
    }
    indices.push(shared.get(key))
}
const mesh=D.meshes.new("Match leather")
const ob=D.objects.new("Sunburst",mesh)
C.collection.objects.link(ob)
await bulk.mesh_upload({object:ob.name,positions:new Float32Array(xyz),face_vertices:new Int32Array(faces.map(i=>indices[i])),
    face_sizes:new Int32Array(sizes),colors:new Float32Array(rgba),color_domain:"POINT",uvs:new Float32Array(uv)})
for(const p of mesh.polygons) p.use_smooth=true
C.scene.display.shading.color_type="VERTEX"
const info=await ba.export.glb({objects:[ob.name],path:params.assets+"/ball.glb"})
await ba.session.save({path:params.out+"/ball.blend"})
if(params.review) await ba.render.contact_sheet({path:params.out+"/ball.png",preset:"workbench",tile_width:480,tile_height:480,
    views:[[1,-4,1],[0,-3.6,0],[3,2,1],[.4,-2,.2]].map(location=>({location,target:[0,0,0]}))})
return info
