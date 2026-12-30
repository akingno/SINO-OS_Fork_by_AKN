// pvsh is the sole owner of each leader WAIT handle. Keep the slot until
// its notice can be printed, even if another job owns the terminal.
struct ShellJob {
  u32 group;
  int handle;
  bool save, redirected, pipeline, stopped, notice;
  u64 order;
  int saveError;
  ProcessCompletion result;
  char command[SHELL_LINE];
  char executable[SHELL_PATH_BYTES];
};
static ShellJob jobs[8];
static u64 jobOrder;
static bool background, exitWarning;

static bool hasJobs() {
  for (auto& j : jobs) if (j.group) return true;
  return false;
}
void ShellDisplay::job(const ShellJob& j) {
  flush();
  fg=palette.index[j.stopped ? shade::Warning : j.handle ? shade::Text :
      !j.saveError && j.result.reason==PROCESS_EXITED && !j.result.code ? shade::Success : shade::Error];
  put("["); integer(1 + (&j-jobs)); put("] ");
  if (j.stopped) put(j.result.detail==STOP_BACKGROUND_INPUT ? "stopped (input)" : "stopped");
  else if (j.handle) put("running");
  else if (j.saveError < 0) { put("save failed "); integer(j.saveError); }
  else if (j.result.reason==PROCESS_EXITED && !j.result.code) put("done");
  else if ((j.result.detail & PROCESS_DETAIL_MASK)==PROCESS_DETAIL_OOM) put("not enough memory");
  else if (j.result.reason==PROCESS_EXITED) { put("exit "); integer(j.result.code); }
  else { put("ended reason="); integer(j.result.reason); }
  put(" "); put(j.command); put("\n");
}
// Only publishing a terminal notification consumes it. A jobs snapshot
// must never steal a completion from the prompt.
static void showJob(ShellJob& j) {
  ShellDisplay display(cli.out,cli.err);
  display.job(j);
  if (display.flush()<0) Exit(1);
  j.notice=false;
  if (!j.handle) j.group=0;
}
static void notices() {
  for (auto& j : jobs) if (j.notice) showJob(j);
}
static bool pendingSave, exitSaveFailed;
static int saveWorkspace() {
#ifdef PAVONIS_SHELL_BRIDGE
  if (streq(shellMode,"shell-commit-test")) { Log("EXT2 COMMIT ARM\n"); Yield(100); }
#endif
  CommitInfoV2 saved;
  int rc=DirectoryCommitV2(homeDirectory,&saved);
  pendingSave=rc<0;
  return rc;
}
static void saveFailure(int rc) {
  put("save failed "); integer(rc);
  put("; published changes are not confirmed durable\n");
}
static ShellJob& collectJob(const ProcessCompletion& result,bool draining=false) {
  for (auto& j : jobs) if (j.group==result.pid) {
    j.result=result;
    j.notice=true;
    j.stopped=result.reason==PROCESS_STOPPED;
    if (j.stopped) j.order=++jobOrder;
    else {
      Close(j.handle);
      j.handle=0;
      if (j.redirected || j.save) {
        if (draining) pendingSave=true;
        else j.saveError=saveWorkspace();
      }
    }
    return j;
  }
  Exit(1);
  return jobs[0];
}
static void pollJobs() {
  if (!hasJobs()) return;
  ProcessCompletion result{};
  for (;;) {
    int rc=PollJob(&result);
    if (rc==S_AGAIN || rc==S_NOTFOUND) break;
    if (rc<0) Exit(1);
    collectJob(result);
  }
  notices();
}
// Cancel every group first. A leader may already have exited while a
// descendant still holds writable streams. Only job completion is final.
static void requestExit(int code,bool confirmed) {
  execution.stop=true;
  pollJobs();
  if (hasJobs() && !confirmed) {
    put("active jobs; repeat exit or Ctrl+D to end them\n");
    exitWarning=true;
    return;
  }
  const u32 begin=StreamTicks();
  u32 budget=5000;
#ifdef PAVONIS_SHELL_BRIDGE
  if (streq(shellMode,"shell-chain-test") && getenv("EXIT_TIMEOUT")) budget=0;
#endif
  int failure=0;
  for (auto& j:jobs) if (j.handle) {
    int rc=CancelJob(j.group);
    if (rc<0 && rc!=S_CLOSED && !failure) failure=rc;
  }
  for (auto& j:jobs) while (j.handle && !failure) {
    u32 elapsed=StreamTicks()-begin;
    if (elapsed>=budget) { failure=S_TIMEOUT; break; }
    ProcessCompletion result{};
    int rc=WaitJob(j.handle,&result,budget-elapsed);
    if (rc<0) { failure=rc; break; }
    collectJob(result,true);
  }
  if (failure) {
    notices();
    put("exit: job cleanup failed "); integer(failure); put("; retry exit\n");
  } else {
    int rc=pendingSave && writable ? saveWorkspace() : S_OK;
    if (rc>=0) Exit(code);
    saveFailure(rc);
    if (confirmed && exitSaveFailed) {
      put("exit: leaving with unconfirmed changes\n");
      Exit(code);
    }
    exitSaveFailed=true;
    put("exit: retry to save changes, repeat exit to leave if saving fails\n");
    notices();
  }
  exitWarning=true;
  status(1,PROCESS_EXITED,0);
}
static void waitForeground(ShellJob& j) {
  ProcessCompletion result{};
  do {
    if (WaitJob(0,&result,0)<0) Exit(1);
  } while (&collectJob(result)!=&j);
  j.notice=false;
  if (!j.stopped) j.group=0;
  u32 reason = result.reason;
  i32 code = result.code;
  if (result.detail & JOB_INPUT_CANCELED) {
    result.detail &= PROCESS_DETAIL_MASK;
    reason=PROCESS_CANCELED;
    execution.stop=true;
  }
  if (reason != PROCESS_EXITED) {
    code = reason == PROCESS_CANCELED  ? 130
           : reason == PROCESS_FAULTED ? 128 + (i32)result.vector
                                       : 137;
    if (reason == PROCESS_STOPPED) { showJob(j); code=148; execution.stop=true; }
    else if (reason==PROCESS_CANCELED) put("canceled\n");
    else if ((result.detail & PROCESS_DETAIL_MASK) == PROCESS_DETAIL_OOM) { put("ended: not enough memory\n"); }
    else if (reason==PROCESS_FAULTED) {
      const char* why=(result.detail & PROCESS_DETAIL_MASK)==PROCESS_DETAIL_STACK?"stack exhausted":
        result.vector==0?"divide error":result.vector==6?"illegal instruction":
        result.vector==13?"general protection":result.vector==14?"bad memory access":
        result.vector==16?"floating point error":"CPU exception";
      char address[]="0x00000000";
      for (int i=0;i<8;++i) address[9-i]="0123456789ABCDEF"[(result.fault_eip>>(4*i))&15];
      put("crashed: "); put(why); put(" at "); put(address);
      char name[128];
      if (!j.pipeline && symbols::resolve(j.executable,result.fault_eip,name)) {
        put(" in "); put(name);
      }
      put(" (details: dmesg)\n");
    }
    else { put("task ended reason="); integer((i32)reason); put("\n"); }
  }
  if (j.saveError<0) {
    saveFailure(j.saveError);
    put("command status "); integer(code); put("\n");
    if (!code) code=1;
  }
  status(code, reason, 0);
  last_completion=result;
  notices();
}
static void resumeJob(bool foreground) {
  if (usage(1,2)) return;
  ShellJob* selected=nullptr;
  if (words.argc==2) {
    i32 id;
    if (!shell_integer(args[1],&id) && id>=1 && id<=8 && jobs[id-1].group)
      selected=&jobs[id-1];
  } else {
    for (auto& j : jobs)
      if (j.group && (!selected || j.order>selected->order)) selected=&j;
  }
  if (!selected) { put("no such job\n"); status(1,PROCESS_EXITED,0); return; }
  ShellJob& j=*selected;
  // Once foreground changes the Shell can no longer print.
  if (foreground) { put(j.command,shade::Text); put("\n",shade::Text); }
  int rc=ContinueJob(j.group,foreground ? PROCESS_FOREGROUND : 0);
  if (rc==S_INTERRUPTED) { cancelLine(); return; }
  if (rc<0) {
    put(rc==S_BUSY ? "job already running\n" : "job unavailable\n");
    status(1,PROCESS_EXITED,rc);
    return;
  }
  j.stopped=false;
  if (foreground) { position=available; waitForeground(j); }
  else { j.order=++jobOrder; showJob(j); status(0,PROCESS_EXITED,0); }
}
// Reverse construction keeps only the leader WAIT and one upstream writer
// between stages. All children are parked until the final ContinueJob.
struct PipelineLaunch {
  u32 pids[8], count, writer;
  int leader;
  bool save, needsInput, dirty, checking, valid;
  int deferredError;
  const char* deferredName;
  const ShellStage* redirects;
  ShellJob* slot;

  void finishRedirects() {
    if (!dirty) return;
    dirty=false;
    int rc=saveWorkspace();
    if (rc<0) {
      saveFailure(rc);
      if (!execution.condition) status(1,PROCESS_EXITED,0);
    }
  }
  void rollback() {
    if (writer) Close(writer);
    if (count) {
      int rc=CancelJob(pids[0]);
      if (rc<0 && rc!=S_CLOSED) Exit(1);
      ProcessCompletion ignored{};
      if (WaitJob(leader,&ignored,0)<0) Exit(1);
      Close(leader);
    }
    if (deferredError) ShellBindings{}.launchError(deferredError,deferredName);
    finishRedirects();
  }
  void launch(u32 rights,const char* image=nullptr,bool search=false,bool commitsOwnFile=false) {
    ShellBindings streams;
    if (checking || (redirects && !needsInput && !count)) {
      if (!fitsStartup()) { put("argument limit\n"); status(2,PROCESS_EXITED,0); return; }
      if (redirects && !streams.validate()) return;
      if (checking) { valid=true; return; }
    }
    if (!slot) {
      for (auto& j : jobs) if (!j.group) { slot=&j; break; }
      if (!slot) { put("job limit (8)\n"); status(1,PROCESS_EXITED,S_LIMIT); return; }
    }
    PipePair pipe{};
    if (needsInput) {
      int rc=PipeCreate(PIPE_DEFAULT_BYTES,&pipe);
      if (rc<0) { start_error(rc); return; }
      streams.bind(streams.in,pipe.read);
    }
    const u32 downstream=writer;
    if (downstream) streams.bind(streams.out,downstream);
    writer=pipe.write;
    sampleSlots();
    if (redirects && !streams.apply(*redirects,dirty)) return;
    ProcessCreateSpec spec{};
    spec.size = sizeof(spec);
    spec.version = 1;
    spec.policy = PROCESS_STRICT;
    spec.job = count ? pids[0] : PROCESS_NEW_JOB;
    spec.image_directory = FS_AT_CWD;
    spec.path = (u32)(image ? image : "/boot/gcmd.xqtb");
    spec.in = streams.in;
    spec.out = streams.out;
    spec.err = streams.err;
    if (rights) {
      spec.directory = root;
      spec.directory_rights = rights;
    }
    u32 pid=0;
    if (image) spec.startup_flags=INHERIT_FS;
    // Only this gcmd tool needs the launching Shell's display context.
    // Do not trust an inherited variable to enable terminal escapes remotely.
    char context[]="PVSH_DISPLAY=000";
    char* style=context+sizeof(context)-4;
    style[0]=colorConsole ? '1' : '0';
    style[1]+=(char)palette.index[shade::Background];
    style[2]="0123456789abcdef"[palette.index[shade::Text]];
    const char* fetchEnv[]={context,nullptr};
    const bool fetch=!image && streq(args[0],"pavofetch");
    // Clear while pvsh still owns the foreground, after binding stdout.
    if (fetch && colorConsole && words.argc==1 && !background &&
        !needsInput && !downstream && streams.out==cli.out) {
      const int rc=clear_display();
      if (rc<0) { status(1,PROCESS_EXITED,rc); return; }
    }
    int handle=search ? searchPath(spec,pid) :
        CreateProcessVector(&spec,&pid,words.argc,args,fetch ? fetchEnv : nullptr);
    sampleSlots();
    if (handle<0) {
      const char* missing=search && handle==S_NOTFOUND?image:nullptr;
      // No reader can run until ContinueJob. Report on the original stderr
      // after rollback instead of writing to a parked downstream process.
      if (downstream && streams.err==downstream) {
        deferredError=handle;
        deferredName=missing;
      } else streams.launchError(handle,missing);
      return;
    }
    if (!count) {
      leader=handle;
      // Only the immutable system mount permits execution. Save the winning
      // absolute spelling before PATH, cwd or the pipeline buffer changes.
      const char* selected=(const char*)spec.path;
      slot->executable[0]=0;
      if (*selected=='/' && strlen(selected)<sizeof(slot->executable))
        copy(slot->executable,selected);
      else if (*selected!='/' && strlen(cwd)+strlen(selected)+2<=sizeof(slot->executable)) {
        copy(slot->executable,cwd);
        u32 at=strlen(cwd);
        if (!at || cwd[at-1]!='/') slot->executable[at++]='/';
        copy(slot->executable+at,selected);
      }
    }
    else Close(handle);
    pids[count++]=pid;
    save |= writable && !commitsOwnFile && (image || (rights & (FS_WRITE | FS_CREATE | FS_REMOVE)));
  }
  void start(const ShellPipeline& plan) {
    const int rc=ContinueJob(pids[0],background ? 0 : PROCESS_FOREGROUND);
    if (rc<0) {
      rollback();
      if (rc==S_INTERRUPTED) cancelLine();
      else start_error(rc);
      return;
    }
    ShellJob& j=*slot;
    j.group=pids[0];
    j.handle=leader;
    j.save=save;
    j.redirected=dirty;
    dirty=false;
    j.pipeline=plan.count>1;
    j.saveError=0;
    j.stopped=false;
    const auto& last=parsed.stages[plan.first+plan.count-1];
    u32 begin=parsed.tokens[parsed.stages[plan.first].first].begin;
    u32 end=background ? parsed.tokens[last.end].end : parsed.tokens[last.end-1].end;
    memcpy(j.command,line+begin,end-begin);
    j.command[end-begin]=0;
    if (background) {
      j.order=++jobOrder;
      showJob(j);
      status(0,PROCESS_EXITED,0);
    } else {
      position=available;
      waitForeground(j);
    }
  }
};
