#include "output.h"
#include "terminal_sdk.h"
#include "clock_text.h"

namespace moon {
constexpr char usage[] =
  "Usage: pom [-s] [YYYY-MM-DD [HH:MM]]\n"
  "  -s  summary only. Default: RTC as UTC. Date alone: noon UTC.\n"
  "  Approximation for 1900-2100. North up, waxing on the right.\n"
  "  + elapsed since previous phase, - time to next phase (days HH:MM).\n";

bool digits(const char* s,int n,u32& v) {
  v=0;
  for (int i=0;i<n;i++) {
    if (s[i]<'0' || s[i]>'9') { return false; }
    v=v*10+s[i]-'0';
  }
  return true;
}

bool parse(CalendarTime& t,const char* date,const char* time) {
  t.size=sizeof(t);
  t.version=1;
  t.hour=12;
  if (strlen(date)!=10 || date[4]!='-' || date[7]!='-' ||
      !digits(date,4,t.year) || !digits(date+5,2,t.month) || !digits(date+8,2,t.day)) {
    return false;
  }
  return !time || (strlen(time)==5 && time[2]==':' &&
                   digits(time,2,t.hour) && digits(time+3,2,t.minute));
}

// Gregorian Julian day number at noon, relative to J2000.0.
double centuries(const CalendarTime& t) {
  int a=(14-(int)t.month)/12, y=t.year+4800-a, m=t.month+12*a-3;
  int day=(int)t.day+(153*m+2)/5+365*y+y/4-y/100+y/400-32045-2451545;
  return (day+(t.hour*3600+t.minute*60+t.second)/86400.0-0.5)/36525.0;
}

double wrap(double a) {
  a-=360*(int)(a/360);
  return a<0?a+360:a;
}

// Reduce to [-pi/2,pi/2] before the odd polynomial. No host libm.
double sine(double degrees) {
  double x=wrap(degrees);
  if (x>180) { x-=360; }
  if (x>90) { x=180-x; }
  if (x< -90) { x=-180-x; }
  x*=0.017453292519943295;
  double z=x*x;
  return x*(1-z/6*(1-z/20*(1-z/42*(1-z/72*(1-z/110)))));
}

// Meeus, Astronomical Algorithms, ch. 48. Keep the direction of the
// phase angle so a crescent on either side has the same illuminated area.
double phase(double t) {
  double d=297.8501921+t*(445267.1114034-0.0018819*t);
  double sun=357.5291092+t*(35999.0502909-0.0001536*t);
  double moon=134.9633964+t*(477198.8675055+0.0087414*t);
  return wrap(d+6.289*sine(moon)-2.100*sine(sun)+1.274*sine(2*d-moon)
              +0.658*sine(2*d)+0.214*sine(2*moon)+0.110*sine(d));
}

void text(pavonis::Output& out,const char* s) { out.write(s,strlen(s)); }

// North up. Coordinates are percentages of the apparent radius, east right.
// Stylised near side following NASA's Northern Hemisphere lunar maria map.
char terrain(int x,int y) {
  struct Patch { int x,y,rx,ry; };
  static constexpr Patch seas[]={
    {-22,-83,28,4},{7,-81,17,3},                          // Frigoris
    {-24,-54,31,24},{-36,-42,20,17},{-16,-37,16,12},    // Imbrium
    {-59,-46,13,14},{-72,-30,13,20},{-62,-18,18,23},    // Procellarum
    {-77,-5,15,21},{-62,5,16,13},{-43,2,19,11},          // Insularum
    {-31,-21,13,8},{-14,-23,8,6},{-7,-5,10,5},
    {-36,18,19,16},{-29,29,12,10},{-61,33,12,11},       // Nubium, Humorum
    {19,-47,17,17},{26,-38,13,11},{13,-31,7,8},         // Serenitatis
    {29,-15,19,16},{44,-17,12,10},{39,-4,10,9},         // Tranquillitatis
    {81,-29,9,12},{65,-23,4,4},                         // Crisium
    {63,8,12,17},{54,2,10,8},{47,26,9,9},               // Fecunditatis, Nectaris
    {80,3,4,6},{84,16,4,6},{-87,29,4,7}
  };
  static constexpr Patch craters[]={
    {-14,-70,4,2},{-33,-17,4,3},{-67,-39,3,2},{-21,-8,2,2},
    {-28,2,2,2},{-9,17,3,3},{-8,26,2,2},{-9,33,3,3},
    {34,20,3,3},{12,38,2,2},{8,56,4,3},{-12,69,4,3},
    {-13,83,6,3},{44,64,4,3},{64,41,3,3},{58,-53,3,2}
  };
  for (auto c:craters) {
    int dx=x-c.x,dy=y-c.y;
    if (dx*dx*c.ry*c.ry+dy*dy*c.rx*c.rx<=c.rx*c.rx*c.ry*c.ry) {
      return dx*dx+dy*dy<6?'O':'o';
    }
  }
  // Tycho's rays fan across the southern highlands.
  int a=x+12,b=y-69;
  if (b<0 && b> -35) {
    if (a>=-1 && a<=1) { return '|'; }
    if ((a+b)*(a+b)<6) { return '/'; }
    if ((a-b)*(a-b)<6) { return '\\'; }
  }
  if (b>0 && b<21 && (a+b)*(a+b)<6) { return '/'; }
  if (b*b<=2 && a*a<380) { return '-'; }
  u32 noise=((u32)x*73856093u)^((u32)y*19349663u);
  noise^=noise>>13;
  for (auto p:seas) {
    int dx=x-p.x,dy=y-p.y;
    if (dx*dx*p.ry*p.ry+dy*dy*p.rx*p.rx<=p.rx*p.rx*p.ry*p.ry) {
      return noise%19==0?'o':'@';
    }
  }
  return noise%43==0?'o':noise%9==0?'.':' ';
}

constexpr const char* phases[]={"New Moon","Waxing Crescent","First Quarter","Waxing Gibbous",
                                "Full Moon","Waning Gibbous","Last Quarter","Waning Crescent"};

// Invert the same phase approximation, bracketing each quarter in ten days.
// A signed angular difference keeps the 360 -> 0 crossing continuous.
int interval(double t,int quarter,bool future) {
  int low=0,high=10*1440;
  while (high-low>1) {
    int mid=(low+high)/2;
    double angle=phase(t+(future?mid:-mid)/(1440.0*36525));
    double diff=wrap(angle-90*quarter+180)-180;
    if (future?diff<0:diff>0) { low=mid; }
    else { high=mid; }
  }
  return high;
}

void duration(pavonis::Output& out,int minutes) {
  char days[12],hm[]="00:00";
  number(minutes/1440,days);
  clock_text::pair(hm,minutes/60%24);
  clock_text::pair(hm+3,minutes%60);
  text(out,"~"); text(out,days); text(out,"d "); text(out,hm);
}

int limb(int radius,int row) {
  int span=radius*radius-4*row*row;
  int edge=0;
  while ((edge+1)*(edge+1)<=span) { ++edge; }
  return edge;
}

void disc(pavonis::Output& out,double t,double angle,double cosine,
          const char* stamp,const char* name,const char* percent) {
  TerminalInfo info{};
  StreamInfo stream{};
  int width=80,height=25;
  bool terminal=QueryStreamInfo(out.handle,&stream)==S_OK && stream.type==STREAM_TERMINAL &&
                TerminalGetInfo(TerminalCurrent(),&info)==S_OK;
  if (terminal) {
    width=info.width;
    height=info.height;
  }
  // Two columns per row for 8x16 cells. Reserve room for the prompt and UTC.
  constexpr int maxRadius=39,side=25;
  int r=maxRadius;
  while (r>=15 && (2*r+1+side>=width || r+3>height)) { r-=2; }
  bool panel=r>=15;
  if (!panel) {
    r=19;
    while (r>3 && (2*r+1>=width || r+5>height)) { r-=2; }
  }
  int quarter=(int)(angle/90);
  for (int row=-r/2;row<=r/2;row++) {
    int edge=limb(r,row),outer=limb(r,row<0?row-1:row+1);
    char line[2*maxRadius+6];
    int n=0,first=-1,end=0;
    for (int x=-r;x<=edge;x++) {
      int ax=x<0?-x:x;
      char c=' ';
      // Keep the dark side blank, except for a faint rim at conjunction.
      bool lit=(angle<180?x:-x)>cosine*(edge+0.5);
      if (terminal && ax<=edge && lit) {
        if (first<0) { first=n; }
        end=n+1;
      }
      if (ax==edge && (lit || cosine>0.99)) {
        c=row*row*36<r*r?'|':row*row*5>=r*r?(row<0?'.':'\''):
            ((row<0)==(x<0)?'/':'\\');
      } else if (ax<edge && lit) {
        if (ax>outer || row==-r/2 || row==r/2) { c=row<0?'-':'_'; }
        else {
          c=terrain(x*100/r,row*200/r);
        }
      }
      line[n++]=c;
    }
    if (panel && row>=-5 && row<=4) {
      while (n<2*r+5) { line[n++]=' '; }
    }
    // The illuminated part of each scanline is one contiguous run.
    if (first>=0) {
      out.write(line,first);
      text(out,"\033[30;47m");
      out.write(line+first,end-first);
      text(out,"\033[0m");
      out.write(line+end,n-end);
    } else {
      out.write(line,n);
    }
    if (panel) {
      switch (row) {
        case -5: text(out,stamp); text(out," UTC"); break;
        case -3: text(out,name); break;
        case -2: text(out,"~"); text(out,percent); text(out,"% illuminated"); break;
        case 0: text(out,phases[quarter*2]); text(out," +"); break;
        case 1: duration(out,interval(t,quarter,false)); break;
        case 3: text(out,phases[(quarter+1)*2%8]); text(out," -"); break;
        case 4: duration(out,interval(t,quarter+1,true)); break;
        default: break;
      }
    }
    text(out,"\n");
  }
  if (!panel) {
    text(out,stamp); text(out," UTC\n"); text(out,name); text(out," ~");
    text(out,percent); text(out,"%\n");
  }
}

int run(int count,char** args,const StartupInfo& io) {
  if (count==2 && (streq(args[1],"--help") || streq(args[1],"-h"))) {
    return StreamWriteAll(io.out,usage,sizeof(usage)-1)==S_OK?0:1;
  }
  bool brief=count>1 && streq(args[1],"-s");
  int first=brief?2:1;
  CalendarTime time{};
  if (first==count) {
    if (Calendar(&time)!=S_OK) {
      constexpr char error[]="pom: RTC unavailable\n";
      StreamWriteAll(io.err,error,sizeof(error)-1);
      return 1;
    }
  } else if (count>first+2 || !parse(time,args[first],count==first+2?args[first+1]:nullptr)) {
    StreamWriteAll(io.err,usage,sizeof(usage)-1);
    return 2;
  }
  char stamp[21];
  if (time.year>2100 || clock_text::dateLine([&](CalendarTime* v) {
        *v=time; return S_OK;
      },stamp)!=S_OK) {
    constexpr char error[]="pom: invalid date or time (1900-2100 UTC)\n";
    StreamWriteAll(io.err,error,sizeof(error)-1);
    return 2;
  }
  stamp[16]=0;
  double angle=phase(centuries(time)),cosine=sine(90+angle);
  int percent=(int)(50*(1-cosine)+0.5);
  int index=(int)((angle+22.5)/45)%8;
  u8 storage[1024];
  pavonis::Output out;
  out.bind(io.out,storage,sizeof(storage));
  char value[12];
  number(percent,value);
  if (!brief) {
    StreamInfo in{},dst{};
    if (QueryStreamInfo(io.out,&dst)==S_OK && dst.type==STREAM_TERMINAL &&
        QueryStreamInfo(io.in,&in)==S_OK && in.type==STREAM_TERMINAL) {
      static pavonis::terminal::Screen screen;
      if (screen.enter(io.in,io.out)<0) { return 1; }
      int rc=screen.clear();
      if (rc>=0) { rc=screen.move(0,0); }
      if (rc>=0) { rc=screen.flush(); }
      if (screen.leave()<0 || rc<0) { return 1; }
    }
    disc(out,centuries(time),angle,cosine,stamp,phases[index],value);
    return out.flush()==S_OK?0:1;
  }
  text(out,stamp);
  text(out," UTC  |  ");
  text(out,phases[index]);
  text(out,"  |  ~");
  text(out,value);
  text(out,"% illuminated\n");
  return out.flush()==S_OK?0:1;
}
}

extern "C" int main(int argc,char** argv,char**) {
  const auto* io=StartupVector();
  if (!io || argc<1 || !argv) { return 1; }
  return moon::run(argc,argv,*io);
}
