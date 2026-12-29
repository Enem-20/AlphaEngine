#ifndef ALPHA_PBR_VULKAN
uniform vec4 params[60];
uniform sampler2D depthAtlas;
uniform sampler2D skyCube;
#ifdef ALPHA_CLUSTERED
uniform sampler2D lightGrid;
#endif
#endif

vec3 linearize(vec3 c) {
    return mix(pow(max((c+.055)/1.055,vec3(0)),vec3(2.4)), c/12.92, lessThanEqual(c,vec3(.04045)));
}
vec3 encode(vec3 c) {
    return mix(1.055*pow(max(c, vec3(0)),vec3(1.0/2.4))-.055, c*12.92, lessThanEqual(c,vec3(.0031308)));
}
vec3 safeUnit(vec3 v) { return v * inversesqrt(max(1e-18,dot(v,v))); }
float sat(float x) { return clamp(x,0.0,1.0); }
// The inline variant reads the std140 block. Larger views use a compact
// [cell offsets | light addresses | records] table in an RGBA8 data texture.
#ifdef ALPHA_CLUSTERED
int gridWord(int address) {
    // LightTable stores 1024 words per row, except for single short rows.
    ivec4 b=ivec4(texelFetch(lightGrid,ivec2(address&1023,address>>10),0)*255.0+.5);
    return b.x | (b.y<<8) | (b.z<<16) | (b.w<<24);
}
vec4 lightRow(int address, int row) {
    int i=address+4*row;
    return intBitsToFloat(ivec4(gridWord(i),gridWord(i+1),gridWord(i+2),gridWord(i+3)));
}
ivec2 lightRange(vec3 point) {
    ivec3 dims=ivec3(params[20].w,params[21].w,params[22].w);
    ivec3 cell=ivec3(clamp((point-params[20].xyz)*params[21].xyz,vec3(0),vec3(dims-1)));
    int i=cell.x+dims.x*(cell.y+dims.y*cell.z);
    return ivec2(gridWord(i),gridWord(i+1));
}
int lightAt(int i) { return gridWord(i); }
#else
vec4 lightRow(int address, int row) { return params[address+row]; }
ivec2 lightRange(vec3 point) { return ivec2(0,int(params[12].x)); }
int lightAt(int i) { return 20+5*i; }
#endif

// Face order is +X, -X, +Y, -Y, +Z, -Z. Keep the major-axis rule identical for
// reflection lookup and point-shadow projection.
int cubeFace(vec3 v) {
    vec3 a = abs(v);
    if (a.x>=a.y && a.x>=a.z) return v.x>=0.0 ? 0 : 1;
    if (a.y>=a.z) return v.y>=0.0 ? 2 : 3;
    return v.z>=0.0 ? 4 : 5;
}
vec3 faceAxis(int face) {
    vec3 a=vec3(0);
    a[face/2]=(face%2==0 ? 1.0 : -1.0);
    return a;
}
vec3 sampleCube(vec3 d) {
    int face=cubeFace(d);
    vec3 v=abs(d);
    vec2 uv=face==0 ? vec2(-d.z,-d.y) : face==1 ? vec2(d.z,-d.y) :
            face==2 ? vec2(d.x,d.z) : face==3 ? vec2(d.x,-d.z) :
            face==4 ? vec2(d.x,-d.y) : vec2(-d.x,-d.y);
    uv=.5+.5*uv/max(max(v.x,v.y),max(v.z,1e-6));
    vec2 grid=params[12].zw;
    vec2 size=vec2(textureSize(skyCube,0))/grid;
    vec2 inset=.5/size;
    int columns=int(grid.x);
    vec2 cell=vec2(face%columns,face/columns);
    return linearize(textureLod(skyCube,(cell+clamp(uv,inset,1.0-inset))/grid,0.0).rgb);
}

float depthTap(int tile,vec2 uv,float depth) {
    int res=int(params[13].x), columns=int(params[13].y), radius=int(params[13].z);
    ivec2 origin=ivec2(tile%columns,tile/columns)*res;
    ivec2 base=ivec2(uv*float(res));
    float lit=0.0;
    for(int y=-radius;y<=radius;++y) for(int x=-radius;x<=radius;++x) {
        ivec2 p=origin+clamp(base+ivec2(x,y),ivec2(0),ivec2(res-1));
        float z=texelFetch(depthAtlas,p,0).r;
        lit+=depth<=z ? 1.0 : 0.0;
    }
    return lit/float((2*radius+1)*(2*radius+1));
}
float visibility(int i, vec3 p, float nl) {
    vec4 cones=lightRow(i,3);
    if(cones.w<.5 || params[5].z<.5) return 1.0;
    int kind=int(lightRow(i,0).w), count=int(cones.w), first=int(cones.z);
    vec3 delta=p-lightRow(i,0).xyz;
    int face=kind==1 ? cubeFace(delta) : 0;
    vec3 direction=kind==1 ? faceAxis(face) : -lightRow(i,1).xyz;
    vec3 right=safeUnit(cross(abs(direction.y)<.99?vec3(0,1,0):vec3(1,0,0),direction));
    vec3 up=cross(direction,right);
    vec2 xy=vec2(dot(delta,right),dot(delta,up));
    float z=dot(delta,direction);
    vec4 bounds=lightRow(i,4);
    float d=kind==0 ? .5+z*bounds.y : z*bounds.y;
    if(d<=0.0 || d>=1.0) return 1.0;
    float slope=(.35+1.25*(1.0-nl))/params[13].x;
    if(kind!=0) {
        vec2 q=xy/max(1e-6,z*bounds.x);
        if(any(greaterThan(abs(q),vec2(1)))) return 1.0;
        return depthTap(first+face,.5+.5*q,d-slope*d*bounds.x);
    }
    float halfSize=bounds.x;
    for(int layer=0;layer<count;++layer) {
        vec2 q=xy/halfSize;
        float edge=max(abs(q.x),abs(q.y));
        if(edge<=1.0) {
            float bias=slope*2.0*halfSize*bounds.y;
            float a=depthTap(first+layer,.5+.5*q,d-bias);
            if(layer+1<count && edge>.85) {
                float b=depthTap(first+layer+1,.5+.25*q,d-2.0*bias);
                return mix(a,b,smoothstep(.85,1.0,edge));
            }
            return a;
        }
        halfSize*=2.0;
    }
    return 1.0;
}

vec3 schlick(vec3 f0,float cosine) {
    float k=1.0-sat(cosine), k2=k*k;
    return mix(f0,vec3(1),k2*k2*k);
}
vec3 shadeLight(int i,vec3 p,vec3 n,vec3 view,vec3 base,vec3 f0,float metal,float rough) {
    vec3 l=lightRow(i,1).xyz;
    float energy=1.0;
    if (lightRow(i,0).w>.5) {
        vec3 offset=lightRow(i,0).xyz-p;
        float d2=dot(offset,offset);
        float u=1.0-d2*lightRow(i,1).w;
        if(u<=0.0 || d2<=1e-10) return vec3(0);
        l=offset*inversesqrt(d2);
        energy=u*u/(1.0+d2);
        if(lightRow(i,0).w>1.5) {
            float a=dot(lightRow(i,1).xyz,l);
            float high=lightRow(i,3).x,low=lightRow(i,3).y;
            energy*=high<=low ? step(low,a) : smoothstep(low,high,a);
        }
    }
    float nl=sat(dot(n,l));
    if(nl<=0.0 || energy<=0.0) return vec3(0);
    vec3 h=safeUnit(view+l);
    float nh=sat(dot(n,h)), nv=sat(dot(n,view));
    float a=rough*rough, a2=a*a, t=nh*nh*(a2-1.0)+1.0;
    float k=(rough+1.0)*(rough+1.0)*.125;
    vec3 f=schlick(f0,dot(h,view));
    vec3 specular=f*(a2/max(1e-10,t*t*4.0*(nl*(1.0-k)+k)*(nv*(1.0-k)+k)));
    vec3 diffuse=base*(1.0-f)*(1.0-metal);
    return (specular+diffuse)*lightRow(i,2).rgb*(energy*nl*visibility(i,p,nl));
}
vec3 environment(vec3 p,vec3 r,float rough) {
    vec3 result=vec3(0);
    if(params[12].z>.5) {
        result=sampleCube(r);
        if(rough>.1) {
            vec3 u=safeUnit(cross(r,abs(r.y)<.99?vec3(0,1,0):vec3(1,0,0)))*rough;
            vec3 v=cross(u,r);
            vec3 blurred=sampleCube(r+u)+sampleCube(r-u)+sampleCube(r+v)+sampleCube(r-v);
            result=mix(result,.25*blurred,rough);
        }
    }
    for(int i=0;i<int(params[12].y);++i) {
        int j=14+i*3;
        vec3 d=p-params[j].xyz;
        float att=sat(1.0-dot(d,d)*params[j].w);
        result+=mix(params[j+2].rgb,params[j+1].rgb,.5+.5*r.y*(1.0-rough))*(att*att);
    }
    return result;
}

vec4 shade(vec2 uv,vec4 tint) {
    vec4 texel=texture(albedo,uv)*tint;
    vec3 base=linearize(texel.rgb);
    vec3 scale=vec3(params[1].w,params[2].w,params[3].w);
    mat3 axes=mat3(params[1].xyz,params[2].xyz,params[3].xyz);
    vec3 p=params[0].xyz+axes*(alphaPosition*scale);
    vec3 view=safeUnit(params[4].xyz-p);
    vec3 geometric=cross(dFdx(p),dFdy(p));
    vec3 n=safeUnit(axes*(alphaNormal*sign(scale)/max(abs(scale),vec3(1e-8))));
    if(dot(n,n)<.01) n=safeUnit(dot(geometric,view)<0.0?-geometric:geometric);
    float rough=max(.08,params[0].w), metal=params[4].w;
    vec3 f0=mix(vec3(.04),base,metal);
    vec3 color=base*(.08+params[5].x);
    if(params[5].w>.5) {
        vec3 weights=n*n;
        vec3 irradiance=weights.x*params[n.x>=0.0?6:7].rgb+
                        weights.y*params[n.y>=0.0?8:9].rgb+
                        weights.z*params[n.z>=0.0?10:11].rgb;
        color+=base*irradiance*(1.0-metal);
    }
    ivec2 range=lightRange(p);
    for(int i=range.x;i<range.y;++i) {
        int j=lightAt(i);
        if(params[5].w>.5 && lightRow(j,2).w>.5) continue;
        color+=shadeLight(j,p,n,view,base,f0,metal,rough);
    }
    if(params[5].y>0.0)
        color+=environment(p,reflect(-view,n),rough)*schlick(f0,dot(n,view))*params[5].y*(1.0-.5*rough);
    return vec4(params[13].w>.5 ? color : encode(color),texel.a);
}
