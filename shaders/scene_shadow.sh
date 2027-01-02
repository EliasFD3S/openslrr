#include "clouds.sh"
#include "coat.sh"

// Below the layer, two points on the same sun ray see the same cloud
// samples. Stage 8 holds this frame's field outdoors and the aperture
// indoors. Keep all four bilinear taps in bounds and reject other suns.
float surfaceCloudShadow(vec3 world, vec3 sun)
{
    if (u_cloudShadow.w <= 0.0 || sun.y < 0.05) return 1.0;
    vec2 error = sun.xz - u_cloudField.zw * sun.y;
    if (world.y < 650.0 && dot(error, error) < 1e-12) {
        vec2 delta = (world.xz - u_cloudField.xy) - world.y * u_cloudField.zw;
        if (max(abs(delta.x), abs(delta.y)) <= 127.5)
            return texture2DLod(s_sunAperture, delta / 256.0 + vec2(0.5, 0.5), 0.0).r;
    }
    return cloudShadow(world, sun);
}

uniform vec4 u_shadowFilter; // 0 sharp, 1 soft, 2 very soft
// Projected depth slope on the actual receiver surface. Keep derivatives
// outside varying bounds branches (uniform light enable/count branches are OK).
vec2 receiverGradientFrom(vec3 dx,vec3 dy)
{
    float determinant=dx.x*dy.y-dx.y*dy.x;
    float scale=max(dot(dx.xy,dx.xy),dot(dy.xy,dy.xy));
    if(abs(determinant)>max(scale*0.00001,1e-18))
        return vec2(dy.y*dx.z-dx.y*dy.z,dx.x*dy.z-dy.x*dx.z)/determinant;
    return vec2(0.0,0.0);
}
vec2 shadowReceiverGradient(vec3 p)
{
    return receiverGradientFrom(dFdx(p), dFdy(p));
}
vec2 clampReceiverGradient(vec2 gradient,float limit)
{
    float length2=dot(gradient,gradient);
    return length2>limit*limit?gradient*(limit*inversesqrt(length2)):gradient;
}
// Bounded ceiling emitters share one downward projection each, not six cube
// faces per tube. The housing limits the direct source to its lower hemisphere.
uniform vec4 u_fixtureParams; // count, inverse atlas size xy, shadows enabled
// Per-frame light data (#254): a 256 x 24 RGBA32F texture read with texelFetch
// instead of ~550 vec4 of fragment constants re-uploaded with every draw.
// Row 0: lamp position+range [0,64), colour*intensity [64,128), attenuation
// [128,192), direction + outer cone [192,256).
// Row 1: per shadowed lamp s, scenery tile matrix [4s,4s+4) and
// tile [96+s], car tile matrix [120+4s,124+4s) and tile [216+s]. Row 2:
// Headlight shadow matrices
// [96,120), tiles [120,126), cutoff + profile row [128,192), horizontal
// axis + vehicle-light marker [192,256). Matrices are stored by column.
// Row 3: 128 X and 128 Z intervals, each holding four 16-bit lamp masks.
// Rows 4 and 5: per vehicle, centre/fade, right/half-width, forward/
// half-length, projected sun (chassis XZ slope, half height, tyre
// margin), then four chassis-relative tyre contact points.
// Row 6: 128 X and 128 Z intervals for vehicle contacts (2 m, wrapped).
// Row 7 when fixtures are present: position, colour, direction, shape,
// tangent in five groups of 16. Shadow matrices at [80+4i,84+4i).
// Next 16 rows as needed: packed headlight responses, one profile per row.
SAMPLER2D(s_lightData, 11);
// Headlight shadow atlas (#283): 3 x 2 tiles, standard depth.
SAMPLER2DSHADOW(s_headlightShadow, 12);
uniform vec4 u_headlightShadow; // atlas texel size
vec4 lightData(int x,int y) { return texelFetch(s_lightData,ivec2(x,y),0); }
mat4 lightMatrix(int x,int y)
{
    return mtxFromCols(lightData(x,y),lightData(x+1,y),lightData(x+2,y),lightData(x+3,y));
}
// Dielectric clear coat. The lamp loop already includes N.L and uses
// irradiance scaled for Lambert diffuse, so the GGX distribution omits pi.
float coatResponse(vec3 n, vec3 view, vec3 light, float alpha)
{
    vec3 h = light + view;
    h *= inversesqrt(max(dot(h, h), 1e-6));
    float nh = saturate(dot(n, h));
    float nv = saturate(dot(n, view));
    float nl = saturate(dot(n, light));
    float a2 = alpha * alpha;
    float d = 1.0 - nh * nh * (1.0 - a2);
    float distribution = a2 / max(d * d, 1e-6);
    // Correlated Smith visibility. Bound glints at silhouettes to prevent
    // a single sample from overwhelming bloom and auto exposure.
    float masking = 0.5 / max(mix(2.0 * nv * nl, nv + nl, alpha), 1e-3);
    return min(8.0, distribution * masking * coatFresnel(dot(view, h)));
}

float fixtureReceiverTap(vec2 uv,vec3 receiver,vec2 receiverUv,vec2 gradient)
{
    float depth=receiver.z+dot(gradient,(uv-receiverUv)*vec2(4.0,3.0))-0.000005;
    return shadow2D(s_fixtureShadow,vec3(uv,depth));
}
// Row 7, 48..63 stores inner cosine (-1 point, -2 rectangle), half size
// and one plus the shadow tile, or zero for an unshadowed fixture.
void fixtureSample(vec3 n,vec3 viewDirection,vec3 toward,float facing,vec3 incident,
                   float visibility,float power,bool specular,float coatAlpha,
                   float d2,float weight,inout vec3 diffuse,inout vec3 highlight)
{
    vec3 radiance=incident*(visibility*weight);
    diffuse+=radiance*facing;
    if(coatAlpha>0.0) {
        // Finite 32 cm diffuser. Decode before integrating the samples.
        float width=min(0.5,sqrt(coatAlpha*coatAlpha+0.0256/d2));
        highlight+=radiance*incident*(facing*coatResponse(n,viewDirection,toward,width));
    } else if(specular) {
        vec3 h=toward+viewDirection;h*=inversesqrt(max(dot(h,h),0.000001));
        highlight+=radiance*facing*pow(max(dot(n,h),0.0),power);
    }
}
// Reflect the authored normal through the geometric face once per pixel.
// The larger cosine picks the lit side without losing a bent leaf normal.
float surfaceFacing(vec3 n, vec3 back, vec3 toward)
{
    return max(0.0, max(dot(n, toward), dot(back, toward)));
}

void fixtureLighting(vec3 n,vec3 back,vec3 viewDirection,vec3 world,vec3 dwx,vec3 dwy,float power,bool specular,
                     float coatAlpha,out vec3 diffuse,out vec3 highlight)
{
    diffuse=vec3(0.0,0.0,0.0);highlight=vec3(0.0,0.0,0.0);
    for(int i=0;i<16;++i) {
        if(float(i)>=u_fixtureParams.x) break;
        vec4 position=lightData(i,7);
        vec4 direction=lightData(32+i,7);
        vec4 shape=lightData(48+i,7);
        bool rect=shape.x < -1.5;
        vec3 delta=position.xyz-world;
        float d2=max(dot(delta,delta),0.001);
        if(!rect && d2>=position.w*position.w) continue;
        vec3 toward=delta*inversesqrt(d2);
        float angle=dot(-toward,direction.xyz);
        float cone=1.0;
        if(shape.x>=0.0)
            cone=shape.x>direction.w ? smoothstep(direction.w,shape.x,angle) : step(direction.w,angle);
        float window=saturate(1.0-pow(d2/(position.w*position.w),2.0));
        float facing=surfaceFacing(n,back,toward);
        if(rect ? angle<=0.0 : facing<=0.0 || cone<=0.0) continue;
        float visibility=1.0;
        if(u_fixtureParams.w>0.5 && shape.w>0.5) {
            int slot=int(shape.w)-1;
            if(shape.x<0.0 && !rect) {
                // Dominant axis, faces +X, -X, +Y, -Y, +Z, -Z.
                vec3 a=abs(delta);
                slot+=a.x>=a.y && a.x>=a.z ? (delta.x<0.0 ? 0 : 1) :
                      a.y>=a.z ? (delta.y<0.0 ? 2 : 3) : (delta.z<0.0 ? 4 : 5);
            }
            mat4 projection=lightMatrix(80+4*slot,7);
            vec4 clip=mul(projection,vec4(world+toward*0.015,1.0));
            vec3 p=clip.xyz/max(clip.w,0.0001);
            visibility=rect ? 1.0 : 0.0;
            if(clip.w>0.0 && all(greaterThan(p,vec3(0.0,0.0,0.0))) &&
               all(lessThan(p,vec3(1.0,1.0,1.0)))) {
                // Project the derivatives taken before any discard. Only
                // lights that reach this pixel need the receiver plane.
                // This also keeps both slopes on the same point-light face.
                vec4 cx=mul(projection,vec4(dwx,0.0)), cy=mul(projection,vec4(dwy,0.0));
                vec2 gradient=receiverGradientFrom((cx.xyz-p*cx.w)/clip.w,(cy.xyz-p*cy.w)/clip.w);
                float row=floor(float(slot)*0.25);
                vec2 tile=vec2((float(slot)-row*4.0)*0.25,row/3.0);
                vec2 uv=tile+p.xy*vec2(0.25,1.0/3.0);
                vec2 texel=u_fixtureParams.yz;
                uv=clamp(uv,tile+texel*1.5,tile+vec2(0.25,1.0/3.0)-texel*1.5);
                // Aligned comparison taps avoid the hardware's hidden PCF
                // neighbours, which cannot have separate receiver depths.
                vec2 grid=uv/texel-vec2(0.5,0.5);
                vec2 base=(floor(grid)+vec2(0.5,0.5))*texel;
                vec2 weight=fract(grid);
                // Sharp retains a narrow, continuous anti-aliased edge.
                if(u_shadowFilter.x<0.5) weight=smoothstep(vec2(0.15,0.15),vec2(0.85,0.85),weight);
                vec2 receiverUv=tile+p.xy*vec2(0.25,1.0/3.0);
                if(u_shadowFilter.x>1.5) {
                    visibility=0.0;
                    // Fractional tent weights move continuously across texels.
                    for(int fy=-1;fy<=2;++fy) for(int fx=-1;fx<=2;++fx) {
                        vec2 offset=vec2(float(fx),float(fy));
                        vec2 tent=max(vec2(2.0,2.0)-abs(offset-weight),vec2(0.0,0.0));
                        float w=tent.x*tent.y;
                        vec2 tap=clamp(base+offset*texel,tile+texel*0.5,
                                       tile+vec2(0.25,1.0/3.0)-texel*0.5);
                        visibility+=w*fixtureReceiverTap(tap,p,receiverUv,gradient);
                    }
                    visibility*=0.0625;
                } else {
                    vec2 a=base,b=base+vec2(texel.x,0.0);
                    vec2 c=base+vec2(0.0,texel.y),d=base+texel;
                    vec2 atlasToLocal=vec2(4.0,3.0);
                    float bias=0.000005;
                    float da=p.z+dot(gradient,(a-receiverUv)*atlasToLocal)-bias;
                    float db=p.z+dot(gradient,(b-receiverUv)*atlasToLocal)-bias;
                    float dc=p.z+dot(gradient,(c-receiverUv)*atlasToLocal)-bias;
                    float dd=p.z+dot(gradient,(d-receiverUv)*atlasToLocal)-bias;
                    visibility=mix(mix(shadow2D(s_fixtureShadow,vec3(a,da)),
                                       shadow2D(s_fixtureShadow,vec3(b,db)),weight.x),
                                   mix(shadow2D(s_fixtureShadow,vec3(c,dc)),
                                       shadow2D(s_fixtureShadow,vec3(d,dd)),weight.x),weight.y);
                }
            }
        }
        if(visibility<=0.0) continue;
        vec4 source=lightData(16+i,7);
        if(rect) {
            // Two Gauss samples per axis. Intensity is total lamp power,
            // independent of area. Each sample is one-sided and uses its
            // own incident vector, distance, range and specular direction.
            vec3 tangent=lightData(64+i,7).xyz;
            vec3 dx=tangent*(shape.y*0.57735027);
            vec3 dy=cross(direction.xyz,tangent)*(shape.z*0.57735027);
            for(int sy=-1;sy<=1;sy+=2) for(int sx=-1;sx<=1;sx+=2) {
                vec3 offset=delta+float(sx)*dx+float(sy)*dy;
                float r2=max(dot(offset,offset),0.001);
                vec3 ray=offset*inversesqrt(r2);
                float falloff=saturate(1.0-pow(r2/(position.w*position.w),2.0));
                float emit=max(dot(-ray,direction.xyz),0.0);
                vec3 incident=source.rgb*(source.w*emit*falloff*falloff/max(r2,0.25));
                fixtureSample(n,viewDirection,ray,surfaceFacing(n,back,ray),incident,
                              visibility,power,specular,coatAlpha,r2,0.25,diffuse,highlight);
            }
        } else {
            vec3 incident=source.rgb*(source.w*window*window/max(d2,0.25))*cone;
            fixtureSample(n,viewDirection,toward,facing,incident,visibility,
                          power,specular,coatAlpha,d2,1.0,diffuse,highlight);
        }
    }
}

// Scenery lamps (#237): street lamps outside garages, unshadowed and
// omnidirectional, separate from the 12 garage fixtures. Count in x,
// grid origin in yz, cells per metre in w (zero for a short list).
uniform vec4 u_lampParams;
// Lamp data in s_lightData row 0 (#254): position+range, rgb*intensity,
// D3D attenuation c, l, q for 1/(c + l*d + q*d*d).
// Shadowed lamps (#237) are the first x entries of the lamp arrays. Each may
// sample a scenery tile (a downward perspective tile of s_fixtureShadow, free
// outside garages) and a car-only tile (a narrow perspective onto the car);
// a strength of 0 in z means no tile.
uniform vec4 u_lampShadowParams;       // count, inverse atlas width/height
// Tile matrices (world -> tile-local uv, depth) and tiles (origin uv,
// strength) in s_lightData row 1 (#254).
float lampShadowTap(vec2 uv,vec3 p,vec2 receiverUv,vec2 gradient,vec2 toLocal)
{
    float depth=p.z+dot(gradient,(uv-receiverUv)*toLocal)-0.000005;
    return shadow2D(s_fixtureShadow,vec3(uv,depth));
}
// Normal offset for a lamp tile (#595). A tile spans a 150-degree cone (the
// car tile a narrower one) in a few hundred texels, so a texel covers tens of
// centimetres on a car near the lamp; the 3 cm push toward the lamp and the
// depth bias left curved bodies shadowing themselves in blotches. Move the
// receiver one tile texel (measured through the tile projection at this
// point) along its face normal, scaled by the sine of the light angle, at
// most 1 m.
vec3 lampNormalOffset(mat4 sampleMatrix,vec3 world,vec3 toward,vec3 face,vec2 texelLocal)
{
    vec4 clip=mul(sampleMatrix,vec4(world,1.0));
    if(clip.w<=0.0) return vec3(0.0,0.0,0.0);
    vec2 p=clip.xy/clip.w;
    vec3 side=normalize(cross(toward,abs(toward.y)<0.99?vec3(0.0,1.0,0.0):vec3(1.0,0.0,0.0)));
    vec3 up=cross(side,toward);
    vec4 ca=mul(sampleMatrix,vec4(side,0.0)),cb=mul(sampleMatrix,vec4(up,0.0));
    float perMeter=min(length((ca.xy-p*ca.w)/clip.w),length((cb.xy-p*cb.w)/clip.w));
    float texelWorld=min(max(texelLocal.x,texelLocal.y)/max(perMeter,1e-4),1.0);
    float facing=dot(face,toward);
    return face*(texelWorld*sqrt(saturate(1.0-facing*facing)));
}
float lampTileVisibility(mat4 sampleMatrix,vec4 tileInfo,vec2 size,vec3 world,vec3 toward,bool rim,vec3 face)
{
    world+=lampNormalOffset(sampleMatrix,world,toward,face,u_lampShadowParams.yz/size);
    vec4 clip=mul(sampleMatrix,vec4(world+toward*0.03,1.0));
    vec3 p=clip.xyz/max(clip.w,0.0001);
    // Derivatives before the varying bounds branch, as for the fixtures.
    vec2 gradient=shadowReceiverGradient(p);
    float visibility=1.0;
    if(clip.w>0.0 && all(greaterThan(p,vec3(0.0,0.0,0.0))) &&
       all(lessThan(p,vec3(1.0,1.0,1.0)))) {
        vec2 tile=tileInfo.xy;
        vec2 texel=u_lampShadowParams.yz;
        vec2 toLocal=vec2(1.0,1.0)/size;
        vec2 receiverUv=tile+p.xy*size;
        vec2 uv=clamp(receiverUv,tile+texel*1.5,tile+size-texel*1.5);
        vec2 grid=uv/texel-vec2(0.5,0.5);
        vec2 base=(floor(grid)+vec2(0.5,0.5))*texel;
        vec2 weight=fract(grid);
        if(u_shadowFilter.x<0.5) weight=smoothstep(vec2(0.15,0.15),vec2(0.85,0.85),weight);
        float shadow;
        if(u_shadowFilter.x>1.5) {
            shadow=0.0;
            for(int fy=-1;fy<=2;++fy) for(int fx=-1;fx<=2;++fx) {
                vec2 offset=vec2(float(fx),float(fy));
                vec2 tent=max(vec2(2.0,2.0)-abs(offset-weight),vec2(0.0,0.0));
                vec2 tap=clamp(base+offset*texel,tile+texel*0.5,tile+size-texel*0.5);
                shadow+=tent.x*tent.y*lampShadowTap(tap,p,receiverUv,gradient,toLocal);
            }
            shadow*=0.0625;
        } else {
            shadow=mix(mix(lampShadowTap(base,p,receiverUv,gradient,toLocal),
                           lampShadowTap(base+vec2(texel.x,0.0),p,receiverUv,gradient,toLocal),weight.x),
                       mix(lampShadowTap(base+vec2(0.0,texel.y),p,receiverUv,gradient,toLocal),
                           lampShadowTap(base+texel,p,receiverUv,gradient,toLocal),weight.x),weight.y);
        }
        // The tile covers a 150-degree cone; fade to unshadowed at its rim
        // instead of a hard edge (the light there is about a tenth of the peak).
        float fade=rim?1.0-smoothstep(0.75,0.98,length(p.xy*2.0-vec2(1.0,1.0))):1.0;
        visibility=mix(1.0,shadow,fade);
    }
    return mix(1.0,visibility,tileInfo.z);
}
// Street lamp tiles without screen-space derivatives (#250): the receiver
// depth gradient comes from the world-position derivatives taken once per
// pixel, through the tile projection (quotient rule on clip.xyz / clip.w).
// That lets lampLighting skip lamps out of range or facing away before any
// tile work. The kernel is capped: Very soft uses the 2x2 taps on a two-texel
// grid (4 taps) instead of the 4x4 tent (16 taps); sun cascades unchanged.
float lampTileVisibilityFast(mat4 sampleMatrix,vec4 tileInfo,vec2 size,vec3 world,vec3 toward,
                             bool rim,vec3 dwx,vec3 dwy,vec3 face)
{
    vec2 spacingLocal=(u_shadowFilter.x>1.5?u_lampShadowParams.yz*2.0:u_lampShadowParams.yz)/size;
    world+=lampNormalOffset(sampleMatrix,world,toward,face,spacingLocal);
    vec4 clip=mul(sampleMatrix,vec4(world+toward*0.03,1.0));
    if(clip.w<=0.0) return 1.0;
    vec3 p=clip.xyz/clip.w;
    if(any(lessThanEqual(p,vec3(0.0,0.0,0.0))) || any(greaterThanEqual(p,vec3(1.0,1.0,1.0))))
        return 1.0;
    vec4 cx=mul(sampleMatrix,vec4(dwx,0.0)),cy=mul(sampleMatrix,vec4(dwy,0.0));
    vec2 gradient=receiverGradientFrom((cx.xyz-p*cx.w)/clip.w,(cy.xyz-p*cy.w)/clip.w);
    vec2 tile=tileInfo.xy;
    vec2 texel=u_lampShadowParams.yz;
    vec2 spacing=u_shadowFilter.x>1.5?texel*2.0:texel;
    vec2 toLocal=vec2(1.0,1.0)/size;
    vec2 receiverUv=tile+p.xy*size;
    vec2 uv=clamp(receiverUv,tile+spacing*1.5,tile+size-spacing*1.5);
    vec2 grid=uv/spacing-vec2(0.5,0.5);
    vec2 base=(floor(grid)+vec2(0.5,0.5))*spacing;
    vec2 weight=fract(grid);
    if(u_shadowFilter.x<0.5) weight=smoothstep(vec2(0.15,0.15),vec2(0.85,0.85),weight);
    float shadow=mix(mix(lampShadowTap(base,p,receiverUv,gradient,toLocal),
                         lampShadowTap(base+vec2(spacing.x,0.0),p,receiverUv,gradient,toLocal),weight.x),
                     mix(lampShadowTap(base+vec2(0.0,spacing.y),p,receiverUv,gradient,toLocal),
                         lampShadowTap(base+spacing,p,receiverUv,gradient,toLocal),weight.x),weight.y);
    float fade=rim?1.0-smoothstep(0.75,0.98,length(p.xy*2.0-vec2(1.0,1.0))):1.0;
    return mix(1.0,mix(1.0,shadow,fade),tileInfo.z);
}
// Car lights (#279) are spot lamps: lightData(192+i,0) holds the beam
// direction and the cosine of the outer half-angle, lightData(128+i,0).w the
// inner one. Omnidirectional lamps (street lamps) store an outer cosine of -2.
// lightData(128+i,2).x is the low-beam cutoff: that share of the light goes
// above the beam axis (+1 to +3.4 degrees), so trees and walls ahead are not
// lit like the road the beam is aimed at.
float lampCone(int i, vec3 toward, inout float facing)
{
    vec4 spot=lightData(192+i,0);
    if(spot.w<-1.5) return 1.0;
    float axial = dot(-toward, spot.xyz);
    float cone = smoothstep(spot.w, lightData(128+i,0).w, axial);
    if (cone <= 0.0) return 0.0;
    vec3 beam = lightData(128+i,2).xyz;
    float above = -toward.y - spot.y;
    if (beam.y > 0.0) {
        // Project the authored low-beam pattern with the actual mount.
        // The horizontal field spans 60 degrees. Place the lower hotspot
        // about five degrees down and retain some spill near the edges.
        vec3 right = lightData(192+i,2).xyz;
        above = dot(-toward, cross(spot.xyz, right));
        vec2 uv = 0.5 + vec2(dot(-toward, right) * 0.8660254, -above * 1.75) / max(axial, 0.001);
        vec2 grid = clamp(uv, vec2(0.0,0.0), vec2(1.0,1.0)) * 16.0;
        vec2 cell = min(floor(grid), vec2(15.0,15.0));
        vec2 f = grid - cell;
        vec4 h = lightData(int(cell.x + cell.y * 16.0), int(beam.y));
        vec2 pair = mix(h.xz, h.yw, f.x);
        cone *= mix(0.50, 1.15, mix(pair.x, pair.y, f.y));
        // This path accumulates gamma-encoded radiance. A linear cosine
        // here effectively squared the grazing-angle loss on the road.
        // Roll off high incidence to keep kerbs and walls readable.
        facing = sqrt(facing) / (1.0 + facing);
    } else if (beam.z > 0.5) {
        // Traffic lamps have no shadow tiles. Keep the grazing response
        // on the road but limit the two overlapping spots on a bumper.
        facing = sqrt(facing) / (1.0 + 2.5 * facing);
    }
    return cone * (1.0 - beam.x * smoothstep(0.02, 0.06, above));
}
vec3 lampRadiance(int i,vec3 n,vec3 delta,float d2)
{
    float r2=lightData(i,0).w*lightData(i,0).w;
    if(d2>=r2) return vec3(0.0,0.0,0.0);
    d2=max(d2,0.001);
    float inv=inversesqrt(d2);
    float facing=max(dot(n,delta*inv),0.0);
    float window=saturate(1.0-(d2/r2)*(d2/r2));
    vec3 a=lightData(128+i,0).xyz;
    float cone=lampCone(i,delta*inv,facing);
    return lightData(64+i,0).rgb*(facing*window*window*cone/max(a.x+a.y*d2*inv+a.z*d2,0.25));
}
// Headlight shadow (#283): tile t of the headlight atlas, 2 x 2 compare taps,
// 3 cm normal offset toward the lamp. No derivatives: it runs after the
// per-lamp early-outs.
float headlightVisibility(int t,vec3 world,vec3 toward)
{
    vec4 clip=mul(lightMatrix(96+4*t,2),vec4(world+toward*0.03,1.0));
    if(clip.w<=0.0) return 1.0;
    vec3 p=clip.xyz/clip.w;
    if(any(lessThanEqual(p,vec3(0.0,0.0,0.0))) || any(greaterThanEqual(p,vec3(1.0,1.0,1.0))))
        return 1.0;
    vec4 rect=lightData(120+t,2);
    vec2 uv=rect.xy+p.xy*rect.zw;
    vec2 texel=u_headlightShadow.xy;
    vec2 lo=rect.xy+texel*1.5,hi=rect.xy+rect.zw-texel*1.5;
    float depth=p.z-0.00001;
    float sum=0.0;
    sum+=shadow2D(s_headlightShadow,vec3(clamp(uv+vec2(-0.5,-0.5)*texel,lo,hi),depth));
    sum+=shadow2D(s_headlightShadow,vec3(clamp(uv+vec2( 0.5,-0.5)*texel,lo,hi),depth));
    sum+=shadow2D(s_headlightShadow,vec3(clamp(uv+vec2(-0.5, 0.5)*texel,lo,hi),depth));
    sum+=shadow2D(s_headlightShadow,vec3(clamp(uv+vec2( 0.5, 0.5)*texel,lo,hi),depth));
    return sum*0.25;
}
// Cull conservatively against the two horizontal intervals containing
// this point. Bits follow the uploaded lamp order, including shadow tiles.
uint lowLampBits(int count)
{
    // Keep all shift amounts in [0,31] even on predicated shader paths.
    return count >= 32 ? 0xffffffffu : (1u << uint(clamp(count, 0, 31))) - 1u;
}

uvec2 lampCandidates(vec3 world)
{
    if (u_lampParams.w <= 0.0 || u_lampShadowParams.w > 0.5) {
        int count = int(u_lampParams.x);
        return uvec2(lowLampBits(count), lowLampBits(count - 32));
    }
    vec2 cell = floor((world.xz - u_lampParams.yz) * u_lampParams.w);
    if (any(lessThan(cell, vec2(0.0, 0.0))) || any(greaterThan(cell, vec2(127.0, 127.0))))
        return uvec2(0u, 0u);
    uvec4 bits = uvec4(lightData(int(cell.x), 3)) & uvec4(lightData(128 + int(cell.y), 3));
    return uvec2(bits.x | (bits.y << 16u), bits.z | (bits.w << 16u));
}

int firstLamp(uint bits)
{
#if BGFX_SHADER_LANGUAGE_GLSL
    return findLSB(bits);
#else
    return int(firstbitlow(bits));
#endif
}

// Use the authored ambient colour as the common light level. The upward
// hemisphere sees cool open sky. Downward surfaces receive a weaker,
// warmer bounce. The host fades this to neutral in closed weather.
vec3 outdoorAmbient(vec4 ambient, float up)
{
    vec3 sky = vec3(-0.05, 0.05, 0.17);
    vec3 ground = vec3(-0.18, -0.24, -0.29);
    vec3 scale = vec3(0.025, 0.025, 0.025) + max(up, 0.0) * sky + max(-up, 0.0) * ground;
    return ambient.rgb * (1.0 + ambient.w * scale);
}

// Outdoor lights are authored for additive, gamma-encoded shading.
// Roll off the combined diffuse intensity above the midtones so white
// materials have room for reflections. One scale preserves the light's
// tint. Keep emissive surfaces and individual highlights outside this.
vec3 daylightDiffuse(vec3 ambient, vec3 sun, float direct, float weight)
{
    vec3 light = ambient + sun * direct;
    float peak = max(light.r, max(light.g, light.b));
    // At full strength each additional 0.75 above the knee contributes
    // progressively less. The slope matches the midtones at the knee.
    float excess = max(peak - 0.8, 0.0);
    return light * (1.0 - weight * excess * excess / (max(peak, 0.8) * (excess + 0.75)));
}

// The ground combines reflected light with squared diffuse colour.
// Decode each source before summing so a second lamp cannot brighten
// another lamp's glint. Car clear coat uses its own calibrated gain.
vec3 lampLighting(vec3 n, vec3 cardFront, vec3 cardBack, bool twoSided,
                  vec3 world, vec3 dwx, vec3 dwy, vec3 view,
                  float coatAlpha, bool squareIncident, out vec3 highlight)
{
    vec3 sum=vec3(0.0,0.0,0.0);
    highlight = sum;
    if (u_lampParams.x < 0.5) return sum;
    // Derivatives come from before the material's fade or cutout discard.
    // Face normal on the lit side, for the tiles' normal offset (#595).
    vec3 face=cross(dwx,dwy);
    float faceLength=length(face);
    face=faceLength>1e-12?face/faceLength:n;
    if(dot(face,n)<0.0) face=-face;
    uvec2 candidates = lampCandidates(world);
    uint shadowed = lowLampBits(int(u_lampShadowParams.x));
    uint tiles = candidates.x & shadowed;
    candidates.x &= ~shadowed;
    if(u_lampShadowParams.w<0.5) {
    // Shadowed lamps (#250): out of range or facing away gives no light, so
    // they are skipped before the projection and the shadow lookup.
    for (int k = 0; k < 24 && tiles != 0u; ++k) {
        int s = firstLamp(tiles);
        tiles &= tiles - 1u;
        vec4 lamp = lightData(s, 0);
        vec3 delta = lamp.xyz - world;
        float d2=dot(delta,delta);
        float r2=lamp.w*lamp.w;
        if(d2>=r2 || dot(n,delta)<=0.0) continue;
        vec3 toward=delta*inversesqrt(max(d2,0.001));
        float visibility=1.0;
        if(lightData(96+s,1).z>0.0)
            visibility*=lampTileVisibilityFast(lightMatrix(4*s,1),lightData(96+s,1),
                                               vec2(0.25,1.0/3.0),world,toward,true,dwx,dwy,face);
        if(lightData(216+s,1).z>0.0)
            visibility*=lampTileVisibilityFast(lightMatrix(120+4*s,1),lightData(216+s,1),
                                               vec2(0.125,1.0/6.0),world,toward,false,dwx,dwy,face);
        vec3 incident = lampRadiance(s,n,delta,d2) * visibility;
        sum += incident * (incident + 0.2);
        if (coatAlpha > 0.0) {
            float alpha = min(0.5, coatAlpha + 0.16 * inversesqrt(max(d2, 0.001)));
            highlight += (squareIncident ? incident * incident : incident) * coatResponse(n, view, toward, alpha);
        }
    }
    } else {
    // Reference path (render_debug lamp_shadow_reference): the #237 loop,
    // screen-space derivatives per lamp and the full kernel.
    for(int s=0;s<24;++s) {
        if(float(s)>=u_lampShadowParams.x) break;
        vec3 delta=lightData(s,0).xyz-world;
        float d2=dot(delta,delta);
        vec3 toward=delta*inversesqrt(max(d2,0.001));
        float visibility=1.0;
        if(lightData(96+s,1).z>0.0)
            visibility*=lampTileVisibility(lightMatrix(4*s,1),lightData(96+s,1),
                                           vec2(0.25,1.0/3.0),world,toward,true,face);
        if(lightData(216+s,1).z>0.0)
            visibility*=lampTileVisibility(lightMatrix(120+4*s,1),lightData(216+s,1),
                                           vec2(0.125,1.0/6.0),world,toward,false,face);
        vec3 incident = lampRadiance(s,n,delta,d2) * visibility;
        sum += incident * (incident + 0.2);
        if (coatAlpha > 0.0) {
            float alpha = min(0.5, coatAlpha + 0.16 * inversesqrt(max(d2, 0.001)));
            highlight += (squareIncident ? incident * incident : incident) * coatResponse(n, view, toward, alpha);
        }
    }
    }
    for (int k = 0; k < 64; ++k) {
        int i;
        if (candidates.x != 0u) {
            i = firstLamp(candidates.x);
            candidates.x &= candidates.x - 1u;
        } else if (candidates.y != 0u) {
            i = 32 + firstLamp(candidates.y);
            candidates.y &= candidates.y - 1u;
        } else {
            break;
        }
        vec4 lamp = lightData(i, 0);
        vec3 delta = lamp.xyz - world;
        float r2 = lamp.w * lamp.w;
        float d2=dot(delta,delta);
        // Most lamps are far from a given pixel: skip them before any
        // transcendental work.
        if(d2>=r2) continue;
        d2=max(d2,0.001);
        float inv=inversesqrt(d2);
        float facing=max(dot(n,delta*inv),0.0);
        // Only car lights carry this marker. Street lamps keep their
        // original receiver and shadow sampling.
        if(twoSided && lightData(192+i,2).w>0.5)
            facing=surfaceFacing(cardFront,cardBack,delta*inv);
        if(facing<=0.0) continue;
        float cone=lampCone(i,delta*inv,facing);
        if(cone<=0.0) continue;
        float window=saturate(1.0-(d2/r2)*(d2/r2));
        vec3 a=lightData(128+i,0).xyz;
        vec4 colour=lightData(64+i,0);
        float visibility=1.0;
        if (colour.w>0.5)
            visibility=mix(1.0,headlightVisibility(int(colour.w-0.5),world,delta*inv),lightData(128+i,2).w);
        vec3 incident = colour.rgb*(facing*window*window*cone*visibility/max(a.x+a.y*d2*inv+a.z*d2,0.25));
        sum += incident * (incident + 0.2);
        if (coatAlpha > 0.0)
            highlight += (squareIncident ? incident * incident : incident) *
                         coatResponse(n, view, delta * inv, min(0.5, coatAlpha + 0.16 * inv));
    }
    // Approximate linear light for overlapping lamps in a gamma-encoded
    // scene. Decode as (x + 0.1)^2 - 0.01, then invert after summation.
    // One lamp is unchanged. The linear term preserves dim beam edges
    // and keeps a fading lamp responsive all the way to zero.
    return max(sqrt(sum + 0.01) - 0.1, vec3(0.0, 0.0, 0.0));
}

// Independent interior daylight field; ambient is never multiplied by it.
uniform mat4 u_interiorSunMtx;
uniform vec4 u_interiorSunDir; // toward sun, atlas texel size
uniform vec4 u_interiorSunColor; // direct radiance, enabled
float sunReceiverTap(vec2 uv,vec3 receiver,vec2 gradient)
{
    float depth=receiver.z+dot(gradient,uv-receiver.xy)-0.000002;
    return shadow2D(s_interiorSun,vec3(uv,depth));
}
float interiorSunVisibility(vec3 world)
{
    if(u_interiorSunColor.w<0.5) return 0.0;
    vec3 p=mul(u_interiorSunMtx,vec4(world,1.0)).xyz;
    vec2 gradient=shadowReceiverGradient(p);
    if(any(lessThanEqual(p,vec3(0.0,0.0,0.0))) || any(greaterThanEqual(p,vec3(1.0,1.0,1.0)))) return 0.0;
    vec2 aperture=texture2D(s_sunAperture,p.xy).rg;
    if(aperture.y<=0.0 || p.z<aperture.x-0.0000005) return 0.0;
    float texel=u_interiorSunDir.w;
    vec2 grid=p.xy/texel-vec2(0.5,0.5);
    vec2 base=(floor(grid)+vec2(0.5,0.5))*texel;
    vec2 weight=fract(grid);
    if(u_shadowFilter.x<0.5) weight=smoothstep(vec2(0.15,0.15),vec2(0.85,0.85),weight);
    vec2 a=clamp(base,vec2(texel*0.5,texel*0.5),vec2(1.0-texel*1.5,1.0-texel*1.5));
    vec2 b=a+vec2(texel,0.0),c=a+vec2(0.0,texel),d=a+vec2(texel,texel);
    // Small residual depth bias; a multi-centimetre constant offsets
    // receivers across the paper-thin ceiling/wall junction and leaks sunlight.
    float bias=0.000002;
    float da=p.z+dot(gradient,a-p.xy)-bias;
    float db=p.z+dot(gradient,b-p.xy)-bias;
    float dc=p.z+dot(gradient,c-p.xy)-bias;
    float dd=p.z+dot(gradient,d-p.xy)-bias;
    float result=mix(mix(shadow2D(s_interiorSun,vec3(a,da)),shadow2D(s_interiorSun,vec3(b,db)),weight.x),
               mix(shadow2D(s_interiorSun,vec3(c,dc)),shadow2D(s_interiorSun,vec3(d,dd)),weight.x),weight.y);
    if(u_shadowFilter.x>1.5) {
        result=0.0;
        for(int fy=-1;fy<=2;++fy) for(int fx=-1;fx<=2;++fx) {
            vec2 offset=vec2(float(fx),float(fy));
            vec2 tent=max(vec2(2.0,2.0)-abs(offset-weight),vec2(0.0,0.0));
            float w=tent.x*tent.y;
            vec2 uv=clamp(base+offset*texel,vec2(texel*0.5,texel*0.5),vec2(1.0-texel*0.5,1.0-texel*0.5));
            result+=w*sunReceiverTap(uv,p,gradient);
        }
        result*=0.0625;
    }
    return aperture.y*result;
}
vec3 interiorSunDiffuse(vec3 normal,vec3 world)
{
    return u_interiorSunColor.rgb*max(dot(normal,normalize(u_interiorSunDir.xyz)),0.0)*interiorSunVisibility(world);
}
// Shared world-space visibility; stages are assigned by each material caller.
// x enabled, y atlas texel, z single-field bias, w sun(0)/local(1).
uniform vec4 u_staticShadowParams;
uniform vec4 u_staticShadowEye;
uniform mat4 u_shadowCascades[4];
uniform vec4 u_shadowOrigin;
uniform vec4 u_shadowRanges; // x=0 selects single/local field, otherwise radial splits.
uniform mat4 u_pointShadowFaces[6];
uniform vec4 u_pointShadowParams; // enabled, inv atlas width/height, bias metres
uniform vec4 u_pointLightColor; // source colour and engine intensity
vec3 localLightRadiance(vec3 delta,float range,bool punctual)
{
    float d2=dot(delta,delta);
    float fade=saturate(1.0-d2/(range*range));
    float attenuation=fade*fade/(1.0+d2);
    if(punctual) {
        float window=saturate(1.0-pow(d2/(range*range),2.0));
        attenuation=window*window/max(d2,0.25);
    }
    return u_pointLightColor.rgb*(u_pointLightColor.w*attenuation);
}
float pointShadowVisibility(vec3 world)
{
    vec3 delta=world-u_shadowOrigin.xyz;
    float distance=length(delta);
    if(distance<0.05) return 1.0;
    vec3 a=abs(delta);
    int face=a.x>=a.y && a.x>=a.z ? (delta.x>=0.0?0:1)
           : a.y>=a.z ? (delta.y>=0.0?2:3) : (delta.z>=0.0?4:5);
    vec3 biased=delta*(max(distance-u_pointShadowParams.w,0.0)/distance);
    vec4 clip=mul(u_pointShadowFaces[face],vec4(biased,1.0));
    if(clip.w<=0.0) return 1.0;
    vec3 p=clip.xyz/clip.w;
    if(any(lessThan(p,vec3(0.0,0.0,0.0))) || any(greaterThan(p,vec3(1.0,1.0,1.0)))) return 1.0;
    vec2 scale=vec2(1.0/3.0,0.5);
    float row=step(2.5,float(face));
    vec2 tile=vec2((float(face)-row*3.0)/3.0,row*0.5);
    vec2 texel=u_pointShadowParams.yz;
    vec2 uv=clamp(tile+p.xy*scale,tile+texel*1.5,tile+scale-texel*1.5);
    if(u_shadowFilter.x<0.5) return shadow2D(s_staticShadow,vec3(uv,p.z));
    vec2 offset=texel*(u_shadowFilter.x>1.5?1.0:0.5);
    return (shadow2D(s_staticShadow,vec3(uv+offset,p.z))+
            shadow2D(s_staticShadow,vec3(uv-offset,p.z))+
            shadow2D(s_staticShadow,vec3(uv+vec2(offset.x,-offset.y),p.z))+
            shadow2D(s_staticShadow,vec3(uv+vec2(-offset.x,offset.y),p.z)))*0.25;
}
// The four samples span offsets -1, 0, 1 and 2 from the base texel.
// Their distances depend only on the fractional phase along this axis.
vec4 shadowAxisWeights(float t, bool wide)
{
    float r = 1.0 - t;
    vec4 tent = vec4(r, 2.0 - t, 1.0 + t, t) * 0.25;
    if (wide) return tent;
    float r3 = r * r * r, t3 = t * t * t;
    vec4 cubic = vec4(r3, 4.0 - 6.0 * t * t + 3.0 * t3,
                      4.0 - 6.0 * r * r + 3.0 * r3, t3) / 6.0;
    return mix(cubic, tent, 0.25);
}
SAMPLER2DSHADOW(s_staticShadowPrev, 13);
uniform mat4 u_shadowCascadesPrev[4];
// X weights the previous sun atlas during a step (#371). YZW holds
// its last displayed eye in the same render space as u_staticShadowEye.
uniform vec4 u_shadowBlend;
// Receiver offset along its face normal, in cascade texels at a grazing sun.
#define SHADOW_NORMAL_OFFSET 1.0
#define SHADOW_ATLAS s_staticShadow
#define SHADOW_CASCADES u_shadowCascades
#define SHADOW_FIELD_TAP fieldReceiverTap
#define SHADOW_TAP_FIELD shadowTapField
#define SHADOW_SAMPLE_LEVEL shadowSampleLevel
#define SHADOW_CASCADE_VISIBILITY cascadeVisibility
#define SHADOW_COVERAGE 0
#include "scene_shadow_cascade.sh"
#undef SHADOW_ATLAS
#undef SHADOW_CASCADES
#undef SHADOW_FIELD_TAP
#undef SHADOW_TAP_FIELD
#undef SHADOW_SAMPLE_LEVEL
#undef SHADOW_CASCADE_VISIBILITY
#undef SHADOW_COVERAGE
#define SHADOW_ATLAS s_staticShadowPrev
#define SHADOW_CASCADES u_shadowCascadesPrev
#define SHADOW_FIELD_TAP fieldReceiverTapPrev
#define SHADOW_TAP_FIELD shadowTapFieldPrev
#define SHADOW_SAMPLE_LEVEL shadowSampleLevelPrev
#define SHADOW_CASCADE_VISIBILITY cascadeVisibilityPrev
#define SHADOW_COVERAGE 1
#include "scene_shadow_cascade.sh"
#undef SHADOW_ATLAS
#undef SHADOW_CASCADES
#undef SHADOW_FIELD_TAP
#undef SHADOW_TAP_FIELD
#undef SHADOW_SAMPLE_LEVEL
#undef SHADOW_CASCADE_VISIBILITY
#undef SHADOW_COVERAGE
// Tyre smoke's shadow (#454): an orthographic map from the sun fitted to the
// smoke, rgb what the smoke lets through, a the light depth of its front.
// Only receivers below that front darken. Level 0: no gradient needed.
SAMPLER2D(s_smokeShadow, 14);
uniform mat4 u_smokeShadowMtx;
uniform vec4 u_smokeShadowParams; // enabled, depth tolerance
float smokeShadowTransmit(vec3 world)
{
    if(u_smokeShadowParams.x<0.5) return 1.0;
    vec3 p=mul(u_smokeShadowMtx,vec4(world,1.0)).xyz;
    if(p.x<=0.0 || p.y<=0.0 || p.x>=1.0 || p.y>=1.0) return 1.0;
    vec4 smoke=texture2DLod(s_smokeShadow,p.xy,0.0);
    // Even a thick cloud lets 60 % of the sun through: it scatters as much
    // light down as it stops.
    return mix(1.0,max(smoke.r,0.6),smoothstep(smoke.a-u_smokeShadowParams.y,smoke.a+u_smokeShadowParams.y,p.z));
}
float sceneShadowVisibility(vec3 p, vec3 world, vec3 dx, vec3 dy, bool receiveSun, bool twoSided)
{
    if (u_staticShadowParams.x <= 0.0) return 1.0;
    if (u_pointShadowParams.x > 0.5) return pointShadowVisibility(world);
    float distanceToEye = length(world - u_staticShadowEye.xyz);
    if (u_shadowRanges.x > 0.0) {
        if ((!receiveSun && u_staticShadowParams.w <= 0.5) || distanceToEye >= u_shadowRanges.w)
            return 1.0;
        // The visible geometric face stays flat across smoothed edges.
        vec3 face = cross(dx, dy);
        float faceLength = length(face);
        face = faceLength > 1e-12 ? face / faceLength : vec3(0.0,0.0,0.0);
        // All views select the camera's cascades, but the probe can see
        // the other side of a wall. Orient the bias for the current eye.
        vec3 viewEye = mul(u_invView, vec4(0.0, 0.0, 0.0, 1.0)).xyz;
        if (dot(face, viewEye - world) < 0.0) face = -face;
        vec3 relative = world - u_shadowOrigin.xyz;
        float visible = cascadeVisibility(relative, face, dx, dy, distanceToEye, twoSided);
        if (u_shadowBlend.x > 0.0) {
            // Coarse tiles omit casters inside the finer radius. During
            // a fade the live eye can travel well beyond that allowance.
            float oldDistance = length(world - u_shadowBlend.yzw);
            float previous = cascadeVisibilityPrev(relative, face, dx, dy, oldDistance, twoSided);
            if (previous >= 0.0) visible = mix(visible, previous, u_shadowBlend.x);
        }
        float fade = smoothstep(u_shadowRanges.w * 0.9, u_shadowRanges.w, distanceToEye);
        return mix(1.0, mix(visible, 1.0, fade), u_staticShadowParams.x);
    }
    float edge=min(min(p.x,1.0-p.x),min(p.y,1.0-p.y));
    // A fitted interior field (w=0) covers its complete footprint. The
    // projection/tap boundary already rejects points outside that field.
    float fade=1.0;
    if(u_staticShadowEye.w>0.0)
        fade=(1.0-smoothstep(u_staticShadowEye.w*.2,u_staticShadowEye.w,distanceToEye))*smoothstep(0.0,.22,edge);
    float visible=shadowTapField(p,vec2(0.0,0.0),1.0,u_staticShadowParams.z,shadowReceiverGradient(p));
    return mix(1.0,visible,u_staticShadowParams.x*fade);
}
