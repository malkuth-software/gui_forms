"""Draw the bisection and half-turn construction, in units of 1/256 turn."""
from math import pi, sin, cos
from pathlib import Path
from html import escape

INK, GREY, RULE = '#182e44', '#263a48', '#93a6b1'
BLUE, TEAL, RED = '#103868', '#00423b', '#831e11'
WHITE = '#ffffff'
STEP = pi / 128
# Figure 3 of the PSFT paper follows coefficient 301 in a 2048-point FFT.
# In table spacings the argument is 37 + 5/8. Only one bit of the three
# low bits is needed here to tell that the nearer endpoint is 38.
U = 301 * 256 / 2048
BITS = format(int(U), '08b')
OUT = Path(__file__).with_name('gf-bisection.svg')
items = []
add = items.append

def point(p):
    return '%.2f,%.2f' % p

def path(d, c=INK, w=1, fill='none', more=''):
    add(f'<path d="{d}" fill="{fill}" stroke="{c}" stroke-width="{w}" {more}/>')

def line(a, b, c=RULE, w=1, dash=''):
    path('M'+point(a)+'L'+point(b), c, w, more=f'stroke-dasharray="{dash}"' if dash else '')

def dot(p, c=INK, r=3, border=WHITE):
    add(f'<circle cx="{p[0]:.2f}" cy="{p[1]:.2f}" r="{r}" fill="{c}" stroke="{border}" stroke-width="1.2"/>')

def text(x, y, t, c=INK, size=15, a='middle', bold=False):
    weight = ' font-weight="700"' if bold else ''
    add(f'<text x="{x:.2f}" y="{y:.2f}" font-size="{size}" fill="{c}" text-anchor="{a}"{weight}>{escape(t)}</text>')

def curve(fn, l, r, n=48):
    return 'M'+'L'.join(point(fn(l + (r-l)*k/n)) for k in range(n+1))

def ribbon(a, b, d, e, cap=True):
    def side(p,q):
        x,y=p
        u,v=q
        # Spread each half out before meeting the enlarged arc.
        zz=v-66 if cap else v
        if v>y:
            j,k=y+(zz-y)*.68,y+(zz-y)*.75
        else:
            vv=y-66 if cap else y
            j,k=v+(vv-v)*.75,v+(vv-v)*.68
        return f'C{x:.2f},{j:.2f} {u:.2f},{k:.2f} '+point(q)
    path('M'+point(a)+side(a,d)+'L'+point(e)+side(e,b)+'Z','none',0,'#e1eff3')
    for p,q in [(a,d),(b,e)]:
        path('M'+point(p)+side(p,q),'#468888',.95)

def tess(fn, l, r, n):
    def split(a,b,i):
        m=(a+b)/2
        chosen=a <= U < b
        colors = ['#e2eef8','#86bed9','#3b91b6','#17769a','#07517d'] if chosen else ['#f3f5f7','#d2e1eb','#bccedc','#a7bfcc','#839eaf']
        path('M'+point(fn(a))+'L'+point(fn(m))+'L'+point(fn(b))+'Z', WHITE, .8, colors[i])
        if i<n:
            split(a,m,i+1)
            split(m,b,i+1)
    split(l,r,0)

def top():
    cx,cy,R=110,119,86
    def wheel(q,r=R):
        return cx+r*cos(q*STEP),cy-r*sin(q*STEP)
    def wave(q):
        return 261+q*1.51,cy-R*sin(q*STEP)
    for i in range(1,6):
        radius=11+12*i
        width=256/2**i
        start=int(U//width)*width
        path(curve(lambda v: wheel(v,radius),0,256,144),'#cad9e0',.75)
        path(curve(lambda v: wheel(v,radius),start,start+width),BLUE if i<5 else TEAL,3.4)
        for j in range(2**i):
            line(wheel(j*width,radius-2.5),wheel(j*width,radius+2.5),RULE,.72)
    for j in range(256):
        line(wheel(j,R-6 if j%4 else R-10),wheel(j,R),INK if j%16==0 else GREY,.7)
    line(wheel(0),wheel(128))
    line(wheel(64),wheel(192))
    line((cx,cy),wheel(U),RED,1.6)
    dot((cx,cy),INK,2.8)
    text(cx,23,'½')
    text(cx,224,'1½')
    text(14,124,'1')
    text(206,124,'0')
    for a in (0,128):
        tess(wave,a,a+128,4)
    line((255,cy),(655,cy),GREY,1)
    path(curve(wave,0,256,160),INK,1.7)
    path(curve(wave,32,40),TEAL,4)
    for j,t in [(0,'0'),(64,'½'),(128,'1'),(192,'1½'),(256,'2')]:
        x,y=wave(j)
        line((x,cy+4),(x,cy-4),GREY)
        text(x + (8 if j==128 else 0),cy+22 if j<=64 else cy-10,t)
    text(650,223,'half turns',GREY,14,'end')
    line(wheel(U),wave(U),RED,1.2,'4 4')
    line(wave(U),(wave(U)[0],cy+36),RED,1.2)
    for q in (32,40):
        line(wave(q),(wave(q)[0],cy+36),TEAL,.85,'3 3')
    for p in (wave(U),wheel(U)):
        dot(p,RED,4.6)
    text(301,20,'x = 301/1024',RED,16)
    text(463,61,'sin πx',INK,17)
    return wave(32)[0],wave(40)[0]

def arc(q,lo,w,y):
    # Change basis to chord and outward normal. Normalize the half-chord
    # by sin(h), the sagitta by 1-cos(h) = 2 sin²(h/2). Only the aspect
    # ratio changes. The point keeps its original angular parameter.
    h=w*STEP/2
    t=(q-lo)*2/w-1
    return 340+215*sin(t*h)/sin(h),y-76*(1-(sin(t*h/2)/sin(h/2))**2)

def trace(p,q):
    x,y=p
    a,b=q
    dy, back = {155:(82,30), 335:(10,48), 472:(40,36)}.get(y,(40,30))
    path(f'M{x:.2f},{y:.2f} C{x:.2f},{y+dy:.2f} {a:.2f},{b-back:.2f} {a:.2f},{b:.2f}', RED, 1.35, more='stroke-dasharray="4 3"')

def middle():
    prev=(261+1.51*U-27,155)
    text(59,257,'Index bits',GREY,14)
    # Repeated binary subdivision, showing the sibling at each junction.
    text(59,280,BITS[:5],INK,16,bold=True)
    x,y=59,291
    for j,b in enumerate(map(int, BITS[5:])):
        dest=[363,500,637][j]
        left,right=(x-25,x+25)
        line((x,y),(x,dest-58),TEAL,1.5)
        for choice,u in enumerate((left,right)):
            ink=TEAL if choice==b else '#405468'
            path(f'M{x},{dest-58} C{x},{dest-29} {u},{dest-33} {u},{dest-10}',ink,2.3 if choice==b else 1)
            text(u,dest+6,str(choice),ink,18 if choice==b else 15,'middle',choice==b)
        dot((x,dest-58),TEAL,3)
        x,y=(right if b else left),dest+13
    line((x,y),(x,670),TEAL,1.5)
    text(59,694,BITS,INK,15,bold=True)

    add('<g transform="translate(27,0)">')
    for i in range(3):
        w=8/(2**i)
        lo=int(U//w)*w
        mid=lo+w/2
        y=335+i*137
        fn=lambda q: arc(q,lo,w,y)
        a=mid if U>=mid else lo
        b=a+w/2
        end=733 if i==2 else y+137
        ribbon((fn(a)[0],y),(fn(b)[0],y),(125,end),(555,end),i!=2)
        tess(fn,lo,lo+w,3)
        path(curve(fn,lo,lo+w),INK,1.6)
        path(curve(fn,a,b),TEAL,3.3)
        line((340,y-76),(340,y),GREY,.8,'2.5 3')
        line((125,y),(555,y),GREY,1.2)
        line((fn(a)[0],y),(fn(b)[0],y),TEAL,3)
        for q in [lo,mid,lo+w]:
            x,v=fn(q)
            dot((x,v),INK,2.9)
            text(x if q==mid else x+(-14 if q==lo else 14),v-10 if q==mid else v+5,str(int(q)),INK,15)
        p=fn(U)
        line(p,(p[0],y),RED)
        dot(p,RED,4.9)
        trace(prev,p)
        prev=(p[0],y)
        text(224,y-10,'0',TEAL if U<mid else GREY,15,bold=U<mid)
        text(456 if i<2 else 435,y-10,'1',TEAL if U>=mid else GREY,15,bold=U>=mid)


def detail():
    y=733
    trace((arc(U,36,2,609)[0],609), (125+430*.625,y))
    x=125+430*.625
    line((125,y),(555,y),INK,1.4)
    for j in range(9):
        xx=125+j*430/8
        line((xx,y-5),(xx,y+6),INK)
        text(xx,y+24,str(296+j),RED if j==5 else INK,14)
    text(-6,y,'index',GREY,15,'start')
    text(-6,y+24,'1024x',GREY,15,'start')
    dot((x,y),RED,4.3)
    dot((555,y),BLUE,4.2)
    text(107,y+4,'37')
    text(575,y+4,'38',BLUE,16,bold=True)
    text(x-13,y-12,'37.625',RED,15,'end')
    text(575,712,'nearest',BLUE,14,'start')
    def tan(q):
        return 125+430*q,822+75*(1-q)
    def exact(q):
        # The horizontal ruler spans exactly one spacing. Keep the tangent
        # straight and magnify only the difference tangent minus sine.
        # r is the signed displacement in radians from the right endpoint.
        xx,yy=tan(q)
        r=STEP*(q-1)
        return xx, yy+1700000*(sin(38*STEP)*2*sin(r/2)**2+cos(38*STEP)*(r-sin(r)))
    path(curve(tan,.625,1)+'L'+curve(exact,1,.625)[1:]+'Z','none',0,'#f8d9d2')
    path(curve(tan,0,1.12),BLUE,1.8)
    path(curve(exact,.46,1.12),INK,2.1)
    line((x,y+30),exact(.625),RED,1,'3 4')
    line((555,y+30),exact(1),GREY,1,'3 4')
    line(tan(.625),exact(.625),RED,2.4)
    dot(tan(.625),BLUE,4.4)
    dot(exact(.625),RED,4.4)
    dot(exact(1),INK,4.4)
    text(204,852,'S + (πC)d',BLUE,17)
    text(201,912,'tangent',BLUE,15)
    text(419,933,'sin πx',INK,17)
    line((x,880),(294,943),RED,1.15)
    text(282,950,'correction',RED,16,'end')
    text(575,850,'anchor S',INK,15)
    line((x+4,794),(551,794),RED,1.2)
    path(f'M{x+12},790 L{x+3},794 L{x+12},798',RED,1.4)
    text((x+555)/2,785,'d = −3/1024',RED,15)
    text(420,972,'curvature enlarged',GREY,14,'start')

def draw():
    items.clear()
    add('<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 680 1010" width="680" height="1010" font-family="Portsmouth, sans-serif" stroke-linejoin="round">')
    add('<rect width="680" height="1010" fill="#ffffff"/>')
    a,b=top()
    ribbon((a,155),(b,155),(152,335),(582,335))
    middle()
    detail()
    add('</g></svg>')
    OUT.write_text('\n'.join(items)+'\n')
if __name__=='__main__':
    draw()
