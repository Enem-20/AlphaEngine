// The same affine rows and four influences drive visible and depth geometry.
#ifdef ALPHA_VULKAN_SKIN
layout(location=3) in vec4 alphaExtra0;
layout(location=4) in vec4 alphaExtra1;
layout(set=1,binding=0,std140) uniform Skin {
    #ifndef ALPHA_DEPTH_SKIN
        vec4 lighting[60];
    #endif
    vec4 skinRows[768];
};
#else
layout(location=9) in vec4 alphaExtra0;
layout(location=10) in vec4 alphaExtra1;
uniform vec4 skinRows[ALPHA_SKIN_ROWS];
#endif

vec3 skinVertex(vec3 position, inout vec3 normal) {
    vec4 x=vec4(0), y=vec4(0), z=vec4(0);
    for (int i=0;i<4;i++) {
        int row=3*int(alphaExtra0[i]);
        x+=alphaExtra1[i]*skinRows[row];
        y+=alphaExtra1[i]*skinRows[row+1];
        z+=alphaExtra1[i]*skinRows[row+2];
    }
    vec4 v=vec4(position,1);
    #ifndef ALPHA_DEPTH_SKIN
        normal=vec3(dot(x.xyz,normal),dot(y.xyz,normal),dot(z.xyz,normal));
        normal*=inversesqrt(max(dot(normal,normal),1e-12));
    #endif
    return vec3(dot(x,v),dot(y,v),dot(z,v));
}
