// Shared GL 3.3 / Vulkan fragment stage. Both backends project W with zNear = .05.
#if defined(ALPHA_AMBIENT) || defined(ALPHA_COMBINE) || defined(ALPHA_REFLECT)
#ifdef ALPHA_VK
layout(set=1,binding=0)
#endif
uniform sampler2D auxiliary;
#endif

#if defined(ALPHA_AMBIENT) || defined(ALPHA_REFLECT)
float distanceAt(vec2 uv) {
    return .05 / max(1.e-6, 1.0-texture(auxiliary,uv).r);
}
// Reconstruct view space using the vertical focal length. Shorter adjacent
// differentials keep the normal on the foreground at depth discontinuities.
vec3 surfaceAt(vec2 uv, vec2 scale) {
    return vec3((uv-.5)*scale,-1.0)*distanceAt(uv);
}
vec3 tangentAt(vec2 uv, vec2 d, vec2 scale, vec3 p) {
    vec3 a=surfaceAt(uv+d,scale)-p, b=p-surfaceAt(uv-d,scale);
    return dot(a,a)<dot(b,b)?a:b;
}
vec3 normalAt(vec2 uv, vec2 px, vec2 scale, vec3 p) {
    vec3 n=cross(tangentAt(uv,vec2(px.x,0.),scale,p),tangentAt(uv,vec2(0.,px.y),scale,p));
    return n*inversesqrt(max(dot(n,n),1.e-26));
}
#endif

#if defined(ALPHA_AMBIENT)
float obscurance(vec2 uv,float focal,float range,float bias) {
    vec2 size=vec2(textureSize(auxiliary,0)), px=1.0/size;
    vec2 scale=2.0*size/(size.y*max(.001,focal));
    vec3 p=surfaceAt(uv,scale);
    if (p.z < -1000.0) return 0.0;
    vec3 n=normalAt(uv,px,scale,p);
    float radius=clamp(.44*range*focal*size.y/-p.z,2.,48.);
    vec2 dir=vec2(1.,0.);
    float sum=0.;
    for(int i=1;i<=12;++i) {
        dir=mat2(-.73737,.67549,-.67549,-.73737)*dir;
        vec2 sampleUV=uv+dir*px*(radius*(float(i)/12.0));
        if(any(greaterThan(abs(sampleUV-.5),vec2(.5)))) continue;
        vec3 delta=surfaceAt(sampleUV,scale)-p;
        float d2=dot(delta,delta);
        sum+=max(0.,dot(n,delta)*inversesqrt(max(d2,.000001))-bias)*max(0.,1.-d2/(range*range));
    }
    return sum/6.;
}
#endif

#ifdef ALPHA_REFLECT
// Trace in camera space against the opaque depth pass. Keep the existing
// probe / environment lighting on a miss, or near a screen boundary.
vec3 reflection(vec2 uv, vec3 color, float weight, float range, float focal) {
    vec2 size=vec2(textureSize(auxiliary,0)), px=1./size;
    vec2 scale=2.*size/(size.y*max(.001,focal));
    vec3 p=surfaceAt(uv,scale);
    if(p.z < -1000.) return color;
    vec3 n=normalAt(uv,px,scale,p);
    if(dot(n,n)<.5) return color;
    vec3 ray=reflect(normalize(p),n);
    float bias=max(.002,-p.z*scale.y*px.y);
    vec3 start=p+n*bias;
    float previous=0.;
    for(int i=1;i<=24;++i) {
        float u=float(i)/24.;
        float t=range*u*u;
        vec3 q=start+ray*t;
        if(q.z>=-.05) break;
        vec2 hit=.5+q.xy/(-q.z*scale);
        if(any(greaterThan(abs(hit-.5),vec2(.5)))) break;
        float behind=-q.z-distanceAt(hit);
        if(behind>=0.) {
            // Bisect the first crossing, then reject a silhouette jump.
            for(int j=0;j<4;++j) {
                float mid=(previous+t)*.5;
                q=start+ray*mid;
                hit=.5+q.xy/(-q.z*scale);
                if(-q.z>distanceAt(hit)) t=mid;
                else previous=mid;
            }
            q=start+ray*t;
            hit=.5+q.xy/(-q.z*scale);
            if(-q.z-distanceAt(hit)>max(2.*bias,.02*t) || length((hit-uv)*size)<2.) break;
            vec2 edge=min(hit,1.-hit);
            float fade=smoothstep(0.,.1,min(edge.x,edge.y))*(1.-smoothstep(.7,1.,u));
            return mix(color,textureLod(albedo,hit,0.).rgb,fade*weight);
        }
        previous=t;
    }
    return color;
}
#endif

#if defined(ALPHA_THRESHOLD) || defined(ALPHA_BLUR)
vec3 bright(vec2 uv, float threshold) {
    vec3 v=texture(albedo,uv).rgb;
#ifdef ALPHA_THRESHOLD
    float peak=max(max(v.r,v.g),v.b);
    v*=max(0.,peak-threshold)/max(.0001,peak);
#endif
    return v;
}
#endif

vec4 shade(vec2 uv,vec4 setting) {
#if defined(ALPHA_DEPTH)
    return vec4(vec3(gl_FragCoord.z),1.);
#elif defined(ALPHA_AMBIENT)
    vec4 base=texture(albedo,uv);
    return vec4(base.rgb*clamp(1.-setting.x*obscurance(uv,setting.y,setting.z,setting.w),0.,1.),base.a);
#elif defined(ALPHA_REFLECT)
    vec4 base=texture(albedo,uv);
    if(base.a<=1.) return base;
    return vec4(reflection(uv,base.rgb,min(1.,base.a-1.),setting.x,setting.y),1.);
#elif defined(ALPHA_GRADE)
    vec4 base=texture(albedo,uv);
    float luminance=dot(base.rgb,vec3(.2126,.7152,.0722));
    vec3 graded=(mix(vec3(luminance),base.rgb,setting.y)-.5)*setting.x+.5;
    vec2 p=2.*uv-1.;
    float darken=1.-setting.z*smoothstep(.2,2.,dot(p,p));
    return vec4(clamp(graded*darken,0.,1.),base.a);
#elif defined(ALPHA_THRESHOLD) || defined(ALPHA_BLUR)
    vec2 stepUV=setting.xy/vec2(textureSize(albedo,0));
    vec3 sum=bright(uv,setting.z)*.227027;
    sum+=(bright(uv+stepUV*1.384615,setting.z)+bright(uv-stepUV*1.384615,setting.z))*.316216;
    sum+=(bright(uv+stepUV*3.230769,setting.z)+bright(uv-stepUV*3.230769,setting.z))*.070270;
    return vec4(sum,1.);
#else
    vec4 base=texture(albedo,uv);
#ifdef ALPHA_COMBINE
    base.rgb+=texture(auxiliary,uv).rgb*setting.y;
#endif
    vec3 x=max(vec3(0.),base.rgb*setting.x);
    // Fitted filmic curve followed by display transfer.
    vec3 mapped=clamp((x*(2.51*x+.03))/(x*(2.43*x+.59)+.14),0.,1.);
    return vec4(mix(mapped*12.92,1.055*pow(mapped,vec3(1./2.4))-.055,greaterThan(mapped,vec3(.0031308))),base.a);
#endif
}
