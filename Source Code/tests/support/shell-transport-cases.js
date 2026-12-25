module.exports = [
  {
    "id": "shell.transport.uptime",
    "command": "uptime",
    "status": 0,
    "pattern": "^up [0-9]+ seconds"
  },
  {
    "id": "shell.transport.fragment",
    "command": "mem",
    "status": 0,
    "contains": "Free memory:",
    "fragment": true
  },
  {
    "id": "shell.transport.resync",
    "command": "ps",
    "status": 0,
    "contains": "PID",
    "prefix": "garbage"
  },
  {
    "id": "shell.transport.oversize",
    "command": "",
    "declaredSize": 256,
    "status": -1,
    "output": ""
  },
  {
    "id": "shell.transport.newline",
    "command": "mem\ninvalid",
    "status": -1,
    "output": ""
  },
  {
    "id": "shell.transport.unknown",
    "command": "bridge-no-such-command",
    "status": 1,
    "contains": "unsupported host control operation"
  }
];
