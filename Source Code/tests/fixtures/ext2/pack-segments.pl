use strict; use warnings; use Fcntl qw(SEEK_SET); use Errno qw(ENXIO);
open my $in, '<', $ARGV[0] or die $!; binmode $in; binmode STDOUT;
my $size = -s $in; print "PAVOSEG1", pack('Q<', $size);
my $offset=0;
while ($offset < $size) {
  my $data=sysseek($in,$offset,3);
  if (!defined $data) { last if $! == ENXIO; die $!; }
  my $end=sysseek($in,$data,4); die $! unless defined $end;
  for(my $p=$data; $p<$end; $p+=4096) {
    sysseek($in,$p,SEEK_SET); my $n=sysread($in,my $bytes,4096); die $! unless defined $n;
    print pack('Q<L<',$p,$n),$bytes if $bytes =~ /[^\0]/;
  }
  $offset=$end;
}
