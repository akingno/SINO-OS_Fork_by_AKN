#include "terminal_sdk.h"
#include "stream.h"

namespace winter {
using namespace pavonis::terminal;
// PIT runs at 100 Hz. A late frame samples the trajectory at the current time.
constexpr u32 Step=5;
struct Timed : Native {
  static inline u32 start;
  static int wait(int h) {
    u32 dt=StreamTicks()-start;
    return dt>=Step ? S_TIMEOUT : TerminalWaitInput(h,Step-dt);
  }
};
static Session<Timed> screen;
static u32 seed;
static int w,h,ground;
struct Cell { char ch; u8 ink; };
static Cell *frame,*old;

int absval(int a) { return a<0 ? -a : a; }
int minval(int a,int b) { return a<b ? a : b; }
u32 mix(u32 n) {
  n^=n>>16; n*=0x7feb352d; n^=n>>15; n*=0x846ca68b; return n^(n>>16);
}
void dot(int x,int y,char ch,int fg,int bg=0) {
  if (x>=0 && x<w && y>=0 && y<h) { frame[y*w+x]={ch,(u8)(fg+16*bg)}; }
}
void tree(int x,int base,int size) {
  for (int j=0;j<3;j++) {
    int span=size*(j+2)/5;
    int end=base-1-(2-j)*size/4;
    for (int y=0;y<=span;y++) {
      for (int i=-y;i<=y;i++) {
        bool edge=absval(i)==y;
        dot(x+i,end-span+y,edge ? (i<0?'/':'\\') : ((i+y)%3?'^':'*'),
            edge && (y+j)%4==2 ? 15 : i<0 || edge ? 10 : 2,edge?0:2);
      }
    }
  }
  dot(x,base,'|',6);
}
void village(int t) {
  for (int x=0;x<w;x++) {
    int ridge=ground+absval((x+5*(x/31))%40-20)/13;
    for (int y=ridge;y<h;y++) {
      u32 r=mix(y*w+x);
      dot(x,y,y==ridge?'_':r%43==0?'*':r%17==0?'.':' ',r%43==0?8:15,7);
    }
  }
  for (int i=0;i<w/16;i++) {
    tree(5+i*11,ground,4+mix(i+13)%4);
  }
  tree(w/7,ground+1,minval(12,h/4));
  tree(w/4,ground+2,minval(9,h/5));
  tree(w-6,ground+1,minval(10,h/4));
  int a=w*3/4, b=ground;
  // Amber windowpanes, timber siding and a snow cap.
  for (int j=0;j<6;j++) {
    for (int i=-10;i<=10;i++) {
      int d=absval(i);
      char c=j%2?'=':'-';
      int fg=6,bg=4;
      if (d==10) { c='|'; fg=12; }
      if (d>=4 && d<=8 && j>=1 && j<=3) {
        c=d==6?'|':j==2?'-':'#'; fg=c=='#'?14:6; bg=6;
      }
      if (d<=1 && j>=2) { c=i==1 && j==4?'o':' '; fg=14; bg=6; }
      dot(a+i,b-5+j,c,fg,bg);
    }
  }
  for (int j=0;j<6;j++) {
    dot(a+6,b-12+j,'=',12,4); dot(a+7,b-12+j,'=',12,4);
  }
  for (int j=0;j<6;j++) {
    int span=2*j+2;
    for (int i=-span;i<=span;i++) {
      bool snow=absval(i)>=span-2 || j==5;
      dot(a+i,b-11+j,snow?'_':j==3 && absval(i)<2?'#':'=',snow?15:j==3?14:12,snow?7:4);
    }
  }
  for (int j=0;j<6;j++) {
    int age=(t/4+j*6)%36;
    dot(a+7+age/5+(int)(mix(j)%3)-1,b-13-age/5,age<10?'o':age<23?'~':'.',age<18?7:8);
  }
  for (int j=0;j<h-b-1;j++) {
    for (int i=-2-j;i<=2+j;i++) { dot(a+i-j,b+1+j,'.',15,7); }
  }
}

void rocket(int x,int y,int age,int drift) {
  if (age<0 || age>=30) { return; }
  for (int k=0;k<=7 && k<=age;k++) {
    int u=30-age+k;
    dot(x+drift*u/30,y+(ground-y)*u*(u+30)/1800,
        k==0?'#':k<4?'|':k<6?':':'.',k<3?14:k<6?12:6,k==0?4:0);
  }
}
// Quarter circle sampled at 7.5 degrees, scaled by 256.
int wave(int i) {
  static constexpr int q[]={0,33,66,98,128,156,181,203,222,237,247,254,256};
  i%=48;
  int k=i%24;
  return (i<24?1:-1)*q[k<=12?k:24-k];
}
void burst(int x,int y,int age,int size,u32 salt) {
  if (age<0 || age>=56) { return; }
  int kind=salt%4;
  if (age<6) { dot(x,y,'*',15); dot(x+1,y,'+',14); dot(x-1,y,'+',14); }
  for (int i=0;i<48;i++) {
    u32 r=mix(salt+i);
    if (age>37+(int)(r%19)) { continue; }
    int ray=kind==0?size:size*(6+r%6)/10;
    for (int k=kind==2?8:3;k>=0;k--) {
      int u=age-k;
      if (u<0 || (k && (i%2 || kind==0))) { continue; }
      int radius=ray*u*(110-u)/3000;
      int dx=wave(i+12)*radius/128;
      int dy=wave(i)*radius/256+u*u/(kind==2?240:520);
      bool purple=(salt%5==0 || salt%5==1) && ray*5>=size*4;
      int color=age>41?6:k || (kind==1 && i%3)?12:14;
      if (purple) { color=age>39 || k>1?5:13; }
      dot(x+dx,y+dy,k || age>39?'.':(age+i)%6==0?'+':age<24?'*':'o',color,!k && age<20 && i%3==0?(purple?5:4):0);
    }
  }
}

void year(int t) {
  // Four staggered launches converge on the same beat.
  static constexpr u8 glyphs[][9]={
    {62,99,3,6,12,24,48,96,127},
    {62,99,99,99,99,99,99,99,62},
    {127,127,3,6,12,24,24,24,24}
  };
  int scale=w>=120?3:w>=76?2:1;
  int top=ground/3-3;
  for (int d=0;d<4;d++) {
    int cx=w/2+(2*d-3)*5*scale;
    int u=t-30-d*3;
    rocket(cx,top+4,u+30,(2*d-3)*3);
    if (u<0 || u>=141) { continue; }
    for (int j=0;j<9;j++) {
      for (int i=0;i<7*scale;i++) {
        if (!(glyphs[d==3?2:d%2][j] & (64>>(i/scale)))) { continue; }
        int dx=i-7*scale/2,dy=j-4;
        u32 r=mix(i+91*j+1024*d);
        int spread=minval(20,u);
        int x=cx+dx*spread/20, y=top+4+dy*spread/20;
        int fade=u-94-(int)(r%16);
        if (fade>0) {
          if (fade>14+(int)(r%19)) { continue; }
          dot(x+((int)(r%13)-6)*fade/14,y+fade*fade/60,fade<9?'*':'.',fade<6?14:fade<16?12:6);
        } else {
          bool shine=(u+70-d*9-i-j)%49<3;
          dot(x,y,shine?'*':u<20?'+':'#',shine?15:j<5?14:12,u<20?0:4);
        }
      }
    }
  }
}
void draw(int t,u32 cycle) {
  memset(frame,0,w*h*sizeof(Cell));
  for (int i=0;i<w*ground/66;i++) {
    u32 r=mix(i+seed);
    dot(r%w,(r>>16)%ground,(t+i*17)%105<7?'+':'.',i%5?8:7);
  }
  for (int i=0;i<w/3;i++) {
    u32 r=mix(seed+911+i);
    dot((r%w+t/18)%w,((r>>16)+t/(3+i%4))%ground,i%9?'.':'*',i%4?7:15);
  }
  // Every 24 seconds, leave the centre of the sky to the four numerals.
  for (int i=0;i<29;i++) {
    u32 r=mix(seed+cycle*71+i);
    int u=t+40-17*i;
    bool side=i>=7 && i<=14;
    int x=side?(i%2?w-1-w/12:w/12):w/6+(i%3)*w/4+(int)(r%(w/6));
    int size=side?minval(w/22,ground/5):ground*(8+(r>>8)%4)/33;
    int y=ground/4+(r>>16)%(ground/4);
    rocket(x,y,u,(int)(r%15)-7);
    burst(x,y,u-30,size,r);
    if (r%5<2) { burst(x,y,u-36,size/2,5*(r/5)+2); }
    else if (!side && i%3==0) { burst(x,y,u-39,size*2/3,r+1); }
  }
  year(t-90);
  village(t);
}
int present() {
  int ink=-1,rc=S_OK;
  for (int y=0;y<h;y++) {
    int next=-1;
    for (int x=0;x<w;x++) {
      int n=y*w+x;
      Cell c=frame[n];
      if (old[n].ch==c.ch && old[n].ink==c.ink) { continue; }
      if (x!=next) { rc=screen.move(y,x); }
      if (rc>=0 && ink!=c.ink) { rc=screen.colors(c.ink%16,c.ink/16); ink=c.ink; }
      char ch=c.ch?c.ch:' ';
      if (rc>=0) { rc=screen.text(&ch,1); }
      if (rc<0) { return rc; }
      next=x+1;
    }
  }
  return screen.flush();
}
int setup() {
  w=screen.width(); h=screen.height()-1;
  if (w<48 || h<23) { return S_INVALID; }
  ground=h-h/7;
  free(frame);
  frame=(Cell*)calloc(w*h*2,sizeof(Cell));
  if (!frame) { return S_NOSPC; }
  old=frame+w*h;
  int rc=screen.reset();
  if (rc>=0) { rc=screen.clear(); }
  return rc<0?rc:screen.cursor(false);
}
int show() {
  int rc=setup();
  seed=StreamTicks();
  u32 last=seed,elapsed=0,cycle=0;
  while (rc>=0) {
    Timed::start=StreamTicks();
    elapsed+=Timed::start-last;
    last=Timed::start;
    cycle+=elapsed/2400;
    elapsed%=2400;
    draw(elapsed/Step,cycle);
    rc=present();
    if (rc<0 && rc!=S_CHANGED) { break; }
    if (rc>=0) { memcpy(old,frame,w*h*sizeof(Cell)); }
    while (rc==S_CHANGED || StreamTicks()-Timed::start<Step) {
      Event e{};
      rc=screen.next(e);
      if (rc==S_TIMEOUT) { rc=S_OK; break; }
      if (rc<0) { return rc; }
      if (e.key==Key::Resume || e.key==Key::Resize) {
        rc=setup();
        break;
      }
      if (e.key==Key::Closed || e.key==Key::Eof || (e.key==Key::Text && e.value=='q')) { return S_OK; }
    }
  }
  return rc;
}
}
extern "C" int main() {
  using namespace winter;
  auto* args=StartupVector();
  if (!args || screen.enter(args->in,args->out)<0) { return 1; }
  int result=show();
  free(frame);
  screen.reset();
  screen.clear();
  screen.move(0,0);
  screen.flush();
  screen.leave();
  return result<0?1:0;
}

