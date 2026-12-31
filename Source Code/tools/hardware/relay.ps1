param([string]$Port,[string]$Channel)
$ErrorActionPreference='Stop'
Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Collections.Concurrent;
using System.IO.Pipes;
using System.IO.Ports;
using System.Security.AccessControl;
using System.Security.Principal;
using System.Threading;
using System.Text;
public static class PavonisPort {
    static SerialPort port;
    static readonly BlockingCollection<string> replies=new BlockingCollection<string>();
    static void Client() {
        var acl=new PipeSecurity();
        acl.SetAccessRuleProtection(true,false);
        acl.AddAccessRule(new PipeAccessRule(WindowsIdentity.GetCurrent().User,PipeAccessRights.FullControl,AccessControlType.Allow));
        for(;;) using(var pipe=new NamedPipeServerStream(channel,PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.None,4096,4096,acl)) {
            pipe.WaitForConnection();
            try {
                var reader=new StreamReader(pipe,Encoding.ASCII);
                string line=reader.ReadLine();
                if(line==null || line.Length>32768) continue;
                Console.WriteLine("Q"+line);
                bool connected=true;
                for(;;) {
                    string response=replies.Take();
                    if(connected) try {
                        byte[] output=Encoding.ASCII.GetBytes(response+"\n");
                        pipe.Write(output,0,output.Length);pipe.Flush();
                    } catch(IOException) { connected=false; }
                    if(response!="?") break;
                }
                if(connected)pipe.WaitForPipeDrain();
            } catch(IOException) {}
        }
    }
    static string channel;
    public static void Run(string name,string id) {
        channel=id;
        using(port=new SerialPort(name,115200,Parity.None,8,StopBits.One)) {
            port.ReadBufferSize=65536;port.WriteTimeout=3000;port.ReadTimeout=500;
            port.Open();
            Console.WriteLine("OPEN");
            new Thread(Client){IsBackground=true}.Start();
            new Thread(delegate(){
                try {
                    var buf=new byte[4096];
                    for(;;) try {
                        int n=port.Read(buf,0,buf.Length);
                        if(n>0)Console.WriteLine("R"+Convert.ToBase64String(buf,0,n));
                    } catch(TimeoutException) {}
                } catch(Exception){Environment.Exit(2);}
            }){IsBackground=true}.Start();
            string line;
            while((line=Console.ReadLine())!=null) {
                if(line=="?"){replies.Add(line);continue;}
                if(line.StartsWith("A")){replies.Add(line.Substring(1));continue;}
                byte[] bytes=Convert.FromBase64String(line);
                port.Write(bytes,0,bytes.Length);
            }
        }
    }
}
'@
[PavonisPort]::Run($Port,$Channel)
