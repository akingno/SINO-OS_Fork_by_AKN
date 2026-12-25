// Stable ext2 coverage; each selected group remains below twenty cases.
const writeGroups={write:'backend','write-faults':'faults','write-order':'order'};
if(process.argv[2]==='image') { require('./ext2/image/test'); }
else if(Object.hasOwn(writeGroups,process.argv[2])) { process.argv[2]=writeGroups[process.argv[2]]; require('./ext2/write/host'); }
else require('./ext2/host');
