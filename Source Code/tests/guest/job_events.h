// Included in jobprobe. The session controller drives only the terminal.
static int events(const char* kind,bool strict) {
  ProcessCompletion r{};
  if (strict) {
    require(!QueryCliInfo(&cli),"event arguments");
    int t=TerminalCurrent();
    if (streq(kind,"input") || streq(kind,"mode")) {
      char c;
      require(StreamRead(cli.in,&c,1)==S_AGAIN && !(StreamReady(cli.in)&STREAM_READABLE),"background poll");
      if (streq(kind,"mode")) require(!TerminalMode(t,TERM_PROCESSED),"mode resumed");
      else require(StreamReadBlocking(cli.in,&c,1,500)==1 && c=='Y',"original read resumed");
      return 34;
    }
    if (streq(kind,"resume")) {
      require(!TerminalMode(t,0),"Shell input");
      checkpoint('E');
      const u32 begin=ticks();
      while (!(StreamReady(cli.in)&STREAM_READABLE)) {
        require(ticks()-begin<500,"queued Shell input"); Yield(1);
      }
      for(int i=0;i<2;++i) {
        int h=start(0,i?"/j17-zmode":"/j17-zinput",true,0);
        u32 group=pidOf(h);
        for(int k=0;k<2;++k) {
          require(!ContinueJob(group,0),"bg");
          require(!WaitJob(h,&r,500) && r.reason==PROCESS_STOPPED && r.detail==STOP_BACKGROUND_INPUT,"input stop");
        }
        if (!i) {
          // Observe the stop without consuming the job notification.
          require(!ContinueJob(group,0),"background again");
          ProcessInfoV2 state{sizeof(ProcessInfoV2),2};
          u32 since=ticks();
          do {
            Yield(1);
            require(!ProcessDetails(group,&state) && ticks()-since<500,"background stopped");
          } while (state.state!=PROCESS_STATE_STOPPED);
        }
        require(!ContinueJob(group,PROCESS_FOREGROUND),"fg");
        require(!WaitJob(h,&r,500) && r.code==34 && !Close(h),"resumed result");
      }
      return 0;
    }
    if (streq(kind,"exit")) return 21;
    if (streq(kind,"wait")) { Yield(1000); return 25; }
    if (streq(kind,"raw")) {
      require(!TerminalMode(t,0),"raw mode");
      checkpoint('R');
      TerminalEvent ev{}; u32 begin=ticks();
      while(TerminalNextEvent(t,&ev)==S_AGAIN) { require(ticks()-begin<500,"raw Z"); Yield(1); }
      require(ev.type==TERM_KEY && ev.value==26,"raw key preserved");
      return 22;
    }
    if (streq(kind,"leader")) {
      require(!TerminalMode(t,TERM_ECHO|TERM_PROCESSED),"leader mode");
      child("/j17-zwait");
      return 23;
    }
    if (streq(kind,"active")) {
      require(!TerminalMode(t,TERM_PROCESSED),"processed mode");
      checkpoint('P');
      for (;;) Yield(10);
    }
    if (streq(kind,"objects")) {
      SystemInfo limits{};
      require(!QuerySystemInfo(&limits) && limits.max_handles>32,"event holder capacity");
      for (u32 i=0;i<limits.max_handles-32;++i) {
        require(pavonis::event::create()>0,"worker event");
      }
      // A background read stops only this holder. The parent waits for that
      // notification before admitting the next one, without timing guesses.
      char byte;
      StreamReadBlocking(cli.in,&byte,1,0);
      require(false,"holder unexpectedly resumed");
    }
    if (streq(kind,"many")) {
      SystemInfo limits{};
      require(!QuerySystemInfo(&limits) && limits.max_handles>32,"pool limits");
      const u32 workers=limits.max_objects/(limits.max_handles-32);
      int holder[SESSION_JOB_LIMIT]{};
      require(workers && workers<SESSION_JOB_LIMIT,"holder budget");
      for (u32 i=0;i<workers;++i) {
        holder[i]=start(0,"/j17-zobjects",true,0);
        require(!ContinueJob(pidOf(holder[i]),0) && !WaitJob(holder[i],&r,2000) &&
                r.reason==PROCESS_STOPPED && r.detail==STOP_BACKGROUND_INPUT,"holder ready");
      }
      auto* pins=static_cast<int*>(malloc(limits.max_handles*sizeof(int)));
      require(pins!=nullptr,"event handle storage");
      u32 pinned=0;
      while (pinned<limits.max_handles) {
        const int event=pavonis::event::create();
        if (event==S_LIMIT) { break; }
        require(event>0,"pin shared object");
        pins[pinned++]=event;
      }
      require(pinned && pinned+workers+16<limits.max_handles,"objects exhausted before handles");
      require(start(0,"/j17-zexit",true,0,true)==S_LIMIT,"no object for new job");
      while (pinned) { require(!Close(pins[--pinned]),"release pin"); }
      free(pins);
      for (u32 i=0;i<workers;++i) {
        require(!CancelJob(pidOf(holder[i])) && !WaitJob(holder[i],&r,2000) &&
                r.reason==PROCESS_CANCELED && !Close(holder[i]),"holder teardown");
      }
      int h[SESSION_JOB_LIMIT]; bool reported[SESSION_JOB_LIMIT]{};
      u32 count=0;
      while (count<SESSION_JOB_LIMIT) {
        int handle=start(0,"/j17-zexit",true,0,true);
        if (handle==S_LIMIT) { break; }
        h[count++]=handle;
      }
      require(count>=10 && count<SESSION_JOB_LIMIT,"shared pool exhaustion");
      for (u32 i=0;i<count;++i) { require(!ContinueJob(pidOf(h[i]),0),"background start"); }
      for (u32 i=0;i<count;++i) {
        require(!WaitJob(0,&r,2000) && r.code==21,"any job exits");
        u32 j=0;
        while (j<count && pidOf(h[j])!=r.pid) { ++j; }
        require(j<count && !reported[j],"unique job");
        reported[j]=true;
      }
      require(WaitJob(0,&r,1)==S_NOTFOUND,"all changes consumed");
      // Processes have exited. Pin remaining completions until admission fails again.
      while (count<SESSION_JOB_LIMIT) {
        int handle=start(0,"/j17-zexit",true,0,true);
        if (handle==S_LIMIT) { break; }
        h[count++]=handle;
        require(!ContinueJob(pidOf(handle),0) && !WaitJob(handle,&r,2000),"retain completion");
      }
      require(count<SESSION_JOB_LIMIT,"completion exhaustion");
      for (u32 i=0;i<count;++i) { require(!Close(h[i]),"close job"); }
      const int fresh=start(0,"/j17-zexit",true,0);
      require(!ContinueJob(pidOf(fresh),0) && !WaitJob(fresh,&r,2000) &&
              r.code==21 && !Close(fresh),"job after recovery");
      return 0;
    }
    bool leader=streq(kind,"orphan");
    require(leader || streq(kind,"keys"),"unknown job event");
    if (streq(kind,"keys")) {
      require(!TerminalMode(t,0),"prompt mode");
      checkpoint('S'); readByte();
      int raw=start(0,"/j17-zraw",true,0);
      require(!ContinueJob(pidOf(raw),PROCESS_FOREGROUND) && !WaitJob(raw,&r,500) && r.code==22,"raw result");
      Close(raw);
    }
    const int h=start(0,leader?"/j17-zleader":"/j17-zactive",true,0);
    u32 group=pidOf(h);
    require(!ContinueJob(group,PROCESS_FOREGROUND),"foreground");
    if(leader) require(!WaitProcess(h,&r,500) && r.code==23,"leader exited");
    require(!WaitJob(0,&r,500) && r.reason==PROCESS_STOPPED && r.detail==STOP_CTRL_Z && r.pid==group,"stop result");
    require(WaitJob(h,&r,3)==S_TIMEOUT,"stop once");
    require(!ContinueJob(group,PROCESS_FOREGROUND),"resume group");
    require(!WaitJob(h,&r,500) && r.pid==group &&
      (leader ? r.code==23 : r.reason==PROCESS_CANCELED),"finish after stop");
    require(!WaitJob(h,&r,1) && WaitJob(0,&r,1)==S_NOTFOUND,"repeat specific result only");
    Close(h);
    return 0;
  }
  if (streq(kind,"children")) {
    require(WaitProcess(0,&r,10)==S_NOTFOUND,"no child");
    int h=TestSpawn("/boot/probe.xqtb","/j17-zexit");
    int duplicate=api(SYS_DUP,h,PROCESS_WAIT,0);
    require(duplicate>0 && !Close(h) && !WaitProcess(0,&r,500) && r.pid==pidOf(h) && r.code==21,"ordinary any child");
    require(WaitProcess(0,&r,1)==S_NOTFOUND && !GetProcessResult(duplicate,&r),"deduplicated");
    Close(duplicate);
  } else {
    int owner=TerminalCreate(80,25); char mode[32]; copy(mode,"/j17-z"); copy(mode+6,kind);
    int shell=start(owner,mode,false,0);
    auto marker=[&](char expected) {
      char c=0; u32 begin=ticks();
      while(TerminalDrain(owner,&c,1)==S_AGAIN) { require(ticks()-begin<500,"checkpoint"); Yield(1); }
      require(c==expected,"checkpoint byte");
    };
    auto key=[&](u32 value){ require(!TerminalFeed(owner,TERM_KEY,nullptr,0,value),"control key"); };
    if (streq(kind,"keys")) {
      marker('S'); key(26);
      require(!TerminalFeed(owner,TERM_TEXT,"X",1,0),"prompt still running");
      marker('R'); key(26);
    }
    if (streq(kind,"resume")) {
      marker('E'); require(!TerminalFeed(owner,TERM_TEXT,"X",1,0),"old input");
      TerminalInfo view{}; u32 begin=ticks();
      do { require(!TerminalGetInfo(owner,&view) && ticks()-begin<500,"new reader"); Yield(1); }
      while(view.foreground==pidOf(shell));
      require(!TerminalFeed(owner,TERM_TEXT,"Y\n",2,0),"fresh input");
    } else if(!streq(kind,"many")) {
      bool orphan=streq(kind,"orphan");
      TerminalInfo view{};
      if (orphan) {
        u32 begin=ticks();
        do { require(!TerminalGetInfo(owner,&view) && ticks()-begin<500,"leader transition"); Yield(1); }
        while(view.mode!=(TERM_ECHO|TERM_PROCESSED));
        ProcessInfoV2 p{sizeof(ProcessInfoV2),2};
        while(ProcessDetails(view.foreground,&p)!=S_NOTFOUND) { require(ticks()-begin<500,"leader reaped"); Yield(1); }
      } else marker('P');
      key(26);
      require(!TerminalGetInfo(owner,&view) && view.foreground==pidOf(shell) && !view.mode,"prompt immediately restored");
      u32 begin=ticks();
      do { require(!TerminalGetInfo(owner,&view) && ticks()-begin<500,"foreground restored"); Yield(1); }
      while(view.foreground==pidOf(shell));
      require(view.mode==(orphan ? TERM_ECHO|TERM_PROCESSED : TERM_PROCESSED),"mode restored");
      key(3);
    }
    require(!done(shell).code && !Close(owner),"Shell complete");
  }
  Log("JOB EVENT PASS "); Log(kind); Log("\n"); return 0;
}
