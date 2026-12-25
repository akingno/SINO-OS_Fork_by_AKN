use strict;
use warnings;
my ($windows,$work,$mount)=@ARGV;
sub contents { my ($p)=@_; open my $f,'<:raw',$p or die "$p: $!"; local $/; return <$f>; }
sub run {
  my ($log,@args)=@_;
  my $pid=fork(); defined $pid or die 'fork';
  if(!$pid) { open STDOUT,'>>',$log or die $!; open STDERR,'>&',\*STDOUT or die $!; exec @args; die "exec @args"; }
  waitpid($pid,0); die "signal @args" if $? & 127; return $? >> 8;
}
my @names=qw(append grow create mkdir mkdir-expand publish-absent replace replace-attributes remove hardlink-remove rmdir rename rename-sector rename-directory);
for my $name (@names) {
  my $prefix="$windows/order-$name";
  my ($op,$source,$target)=split /\n/,contents("$prefix.meta");
  for($op,$source,$target) { s/\r$//; }
  my $base=contents("$prefix-base.img");
  my $old=contents("$prefix-old"); my $new=contents("$prefix-new");
  my $trace=contents("$prefix.trace"); my @events;
  while(length $trace) {
    die 'truncated event' if length($trace)<4;
    my $lba=unpack('V',substr($trace,0,4,''));
    if($lba==0xffffffff) { push @events,undef; next; }
    die 'truncated sector' if length($trace)<512;
    push @events,[$lba,substr($trace,0,512,'')];
  }
  open my $report,'>',"$prefix-states.tsv" or die $!;
  print $report "state\tfn\tpreen\tmanual\tfinal\tsha256\n";
  my %seen; my ($states,$manuals,$prefixes,$omissions)=(0,0,0,0);
  my %touched; for my $e (@events) { $touched{$e->[0]}=1 if $e; }
  my @touched=sort {$a<=>$b} keys %touched;
  my $image="$work/state.img";
  my $verify=sub {
    my ($bytes,$label,$omitted)=@_;
    # Exact binary keys, not a probabilistic digest: unchanged sectors do not
    # distinguish states. Avoid writing/hashing the entire image for duplicates.
    my $signature='';
    for my $lba (@touched) {
      my $sector=substr($bytes,$lba*512,512);
      $signature.=pack('V',$lba).$sector if $sector ne substr($base,$lba*512,512);
    }
    return if $seen{$signature}++;
    open my $out,'>:raw',$image or die $!; print $out $bytes; close $out or die $!;
    open my $digest,'-|','sha256sum',$image or die $!;
    my ($hash)=split /\s+/,<$digest>; close $digest or die 'sha256sum';
    ++$states; $omitted?++$omissions:++$prefixes;
    my $log="$prefix-fsck.log";
    open my $head,'>>',$log or die $!; print $head "\nSTATE $label $hash\n"; close $head;
    my $before=run($log,'e2fsck','-fn',$image); die "$name $label initial fsck $before" unless $before==0 || $before==4;
    my $preen=run($log,'e2fsck','-p',$image); my $manual=0;
    if($preen==4 && ($op==6 || $op==7 || $op==13)) {
      ++$manuals; $manual=run($log,'e2fsck','-fy',$image);
      die "$name $label manual repair $manual" unless $manual==0 || $manual==1;
    } else { die "$name $label unexpected preen $preen" unless $preen==0 || $preen==1; }
    my $final=run($log,'e2fsck','-fn',$image); die "$name $label final fsck $final" if $final;
    die "$name $label readonly mount" if run($log,'mount','-t','ext2','-o','loop,ro',$image,$mount);
    my $error;
    eval {
      die 'unrelated content changed' unless contents("$mount/order-anchor") eq "unrelated committed bytes\n";
      my ($s,$t)=("$mount$source","$mount$target");
      if($op==0 || $op==1 || $op==6 || $op==7) {
        die 'target missing' unless -f $t; my $data=contents($t);
        die 'target is neither complete old nor complete new' unless $data eq $old || $data eq $new;
      } elsif($op==2 || $op==5) {
        die 'new target has incomplete content' if -e $t && (!-f $t || contents($t) ne $new);
      } elsif($op==3 || $op==4) { die 'mkdir target type' if -e $t && !-d $t; }
      elsif($op==8 || $op==9) {
        die 'remaining old target corrupt' if -e $s && (!-f $s || contents($s) ne $old);
        die 'surviving hardlink corrupt' if $op==9 && contents("$mount/alias") ne $old;
      } elsif($op==10) { die 'remaining directory type' if -e $s && !-d $s; }
      else {
        die 'both names lost' unless -e $s || -e $t;
        for my $p ($s,$t) {
          next unless -e $p;
          if($op==13) { die 'renamed directory contents' unless -d $p && contents("$p/inside") eq $old; }
          else { die 'renamed file contents' unless -f $p && contents($p) eq $old; }
        }
      }
      1;
    } or $error=$@;
    die "$name $label unmount" if run($log,'umount',$mount);
    die "$name $label: $error" if $error;
    print $report "$label\t$before\t$preen\t$manual\t$final\t$hash\n";
  };
  my $apply=sub { my ($bytes,$event)=@_; substr($$bytes,$event->[0]*512,512,$event->[1]); };
  my $current=$base; my $index=0;
  for my $event (@events) { next unless $event; $apply->(\$current,$event); $verify->($current,'prefix-'.++$index,0); }
  my $durable=$base; my @window; my $window=0;
  for my $event (@events,undef) {
    if($event) { push @window,$event; next; }
    next unless @window;
    ++$window;
    # A write identical to the durable sector has no effect if that address
    # has not previously changed in this window. Keep later restoring writes.
    my %changed; @window=grep {
      my ($lba,$sector)=@$_;
      my $keep=$changed{$lba} || $sector ne substr($durable,$lba*512,512);
      $changed{$lba}=1 if $keep; $keep;
    } @window;
    my $n=@window;
    next unless $n;
    # These deliberately small operations must permit exhaustive subsets.
    # Never silently replace exhaustive coverage by random samples.
    die "$name flush window has $n writes; split fixture or explicitly revise coverage" if $n>16;
    for my $mask (0..(1<<$n)-2) {
      my $state=$durable;
      for my $i (0..$n-1) { $apply->(\$state,$window[$i]) if $mask & (1<<$i); }
      $verify->($state,"window-$window-mask-$mask",1);
    }
    for my $e (@window) { $apply->(\$durable,$e); }
    @window=();
  }
  close $report or die $!;
  open my $summary,'>',"$prefix-summary.json" or die $!;
  print $summary qq({"states":$states,"prefixStates":$prefixes,"omissionStates":$omissions,"manualStates":$manuals});
  close $summary;
  print "PASS $name $states states\n";
}
