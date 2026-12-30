package ms.contour.scope.net

import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.Closeable
import java.io.File
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicReference
import ms.contour.scope.proto.SshClient
import org.apache.sshd.common.file.virtualfs.VirtualFileSystemFactory
import org.apache.sshd.server.Environment
import org.apache.sshd.server.ExitCallback
import org.apache.sshd.server.SshServer
import org.apache.sshd.server.channel.ChannelSession
import org.apache.sshd.server.command.Command
import org.apache.sshd.server.keyprovider.SimpleGeneratorHostKeyProvider
import org.apache.sshd.server.shell.ShellFactory
import org.apache.sshd.sftp.server.SftpSubsystemFactory
import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

/** Independent JVM-only server with loopback address, fixed users and rooted disposable filesystem.
 * The shell is a tiny byte fixture, never an OS process or an arbitrary command interpreter. */
class LiveSshClientTest{
    @Rule @JvmField val temp=TemporaryFolder()
    private val loop=InetAddress.getByName("127.0.0.1")
    private class Fixture(private val folder:File):Closeable{
        val auth=AtomicInteger(0);val shells=AtomicInteger(0);val command=AtomicReference<String>()
        val root=File(folder,"files").apply{mkdirs()}
        val known=File(folder,"must-not-create")
        val server=SshServer.setUpDefaultServer()
        init{
            File(root,"owned.txt").writeText("owned file")
            server.setHost("127.0.0.1");server.setPort(0)
            val keys=SimpleGeneratorHostKeyProvider(File(folder,"fixture-host-key").toPath())
            keys.setAlgorithm("RSA");keys.setKeySize(2048);server.setKeyPairProvider(keys)
            server.setPasswordAuthenticator{user,password,_->auth.incrementAndGet();user=="owned-user"&&password=="owned-pass"}
            server.setPublickeyAuthenticator{_,_,_->false}
            server.setFileSystemFactory(VirtualFileSystemFactory(root.toPath()))
            server.setSubsystemFactories(listOf(SftpSubsystemFactory.Builder().build()))
            server.setShellFactory(ShellFactory{_ ->
                shells.incrementAndGet()
                object:Command{
                    private lateinit var input:InputStream
                    private lateinit var output:OutputStream
                    private lateinit var exit:ExitCallback
                    private var worker:Thread?=null
                    override fun setInputStream(stream:InputStream){input=stream}
                    override fun setOutputStream(stream:OutputStream){output=stream}
                    override fun setErrorStream(stream:OutputStream){}
                    override fun setExitCallback(callback:ExitCallback){exit=callback}
                    override fun start(channel:ChannelSession,env:Environment){
                        worker=Thread{
                            try{
                                output.write("owned-ready\n".toByteArray());output.flush()
                                val b=ByteArrayOutputStream();while(b.size()<32){val ch=input.read();if(ch<0||ch==10)break;b.write(ch)}
                                val marker=b.toString("UTF-8");command.set(marker)
                                if(marker=="fixture"){output.write("owned-reply:fixture\n".toByteArray());output.flush()}
                            }catch(_:Exception){}finally{exit.onExit(0)}
                        }.apply{isDaemon=true;start()}
                    }
                    override fun destroy(channel:ChannelSession){runCatching{input.close()};worker?.interrupt()}
                }
            })
            server.start()
        }
        override fun close(){server.stop(true)}
    }
    private fun lease(f:Fixture,valid:AtomicBoolean=AtomicBoolean(true))=LiveClientSocket("127.0.0.1",f.server.port,loop,
        {valid.get()},{it.bind(InetSocketAddress(loop,0))},{})
    private fun client(f:Fixture,owner:LiveClientSocket,key:ByteArray?=null,confirm:(String)->Boolean)=
        SshClient(f.known,"127.0.0.1",f.server.port,"owned-user","owned-pass",key,owner,confirm)
    private fun fixture()=Fixture(temp.newFolder())
    @Test(timeout=30000) fun actualSftpFileOnlyChannelAndExplicitHostTrust(){
        fixture().use{f->
            val owner=lease(f);val prompts=AtomicInteger(0);val c=client(f,owner){message->assertTrue(message.isNotBlank());assertEquals(0,f.auth.get());prompts.incrementAndGet();true}
            try{
                c.connect();assertTrue(c.connected);assertEquals(1,prompts.get());assertEquals(1,f.auth.get());assertFalse(f.known.exists())
                val fs=c.sftp()
                try{
                    assertTrue(fs.list("/").any{it.name=="owned.txt"})
                    val gate=ms.contour.scope.client.LiveFilePickerGate({1000L},{1L},{owner.valid()},{true})
                    val ticket=gate.begin(ms.contour.scope.client.LiveFilePickerGate.Kind.DOWNLOAD,"/owned.txt")!!
                    assertTrue(gate.suspendOnce());assertTrue(gate.receive(ticket,"content://fixture/document/owned"));assertNull(gate.take(ticket,false))
                    val receipt=gate.take(ticket,true)!!;assertTrue(gate.startRemote(receipt,true));assertFalse(gate.startRemote(receipt,true))
                    val data=ByteArrayOutputStream();fs.download(receipt.ticket.remoteTarget,data);assertEquals("owned file",data.toString("UTF-8"));gate.finish(receipt);assertFalse(gate.active(receipt,true))
                    fs.mkdir("/owned-dir");fs.upload("/owned-dir/temp.txt",ByteArrayInputStream("fixture".toByteArray()))
                    fs.rename("/owned-dir/temp.txt","/owned-dir/renamed.txt")
                    val actual=fs.list("/owned-dir").single{it.name=="renamed.txt"};assertEquals(7L,actual.size)
                    fs.delete(actual);assertTrue(fs.list("/owned-dir").isEmpty())
                    assertEquals(0,f.shells.get());assertEquals(1,f.auth.get());assertFalse(f.known.exists())
                    owner.close()
                    try{fs.list("/");fail("stale SFTP request")}catch(_:java.io.IOException){}
                }finally{fs.close()}
            }finally{c.close()}
        }
    }
    @Test(timeout=30000) fun declineAndNetworkDriftBeforeAuthenticationNeverReuseTrust(){
        fixture().use{f->
            val first=lease(f);val declined=client(f,first){false}
            try{try{declined.connect();fail("untrusted key accepted")}catch(_:Exception){};assertFalse(declined.connected);assertEquals(0,f.auth.get());assertFalse(f.known.exists())}finally{declined.close()}
            val alive=AtomicBoolean(true);val second=lease(f,alive);val prompts=AtomicInteger(0)
            val stale=client(f,second){prompts.incrementAndGet();alive.set(false);assertFalse(second.valid());alive.set(true);true}
            try{try{stale.connect();fail("stale scope accepted")}catch(_:Exception){};assertFalse(stale.connected);assertEquals(1,prompts.get());assertEquals(0,f.auth.get());assertFalse(second.valid())}finally{stale.close()}
            val third=lease(f);val fresh=client(f,third){prompts.incrementAndGet();true}
            try{fresh.connect();assertEquals(2,prompts.get());assertEquals(1,f.auth.get());assertFalse(f.known.exists())}finally{fresh.close()}
        }
    }
    @Test(timeout=30000) fun actualShellOnlyAfterExplicitChannelAndUserByteRequest(){
        fixture().use{f->
            val owner=lease(f);val c=client(f,owner){true};val ready=CountDownLatch(1);val reply=CountDownLatch(1)
            val text=StringBuilder()
            try{
                c.connect();assertEquals(0,f.shells.get());assertNull(f.command.get())
                val abandoned=c.reserveShell();c.closeShell()
                try{c.runShell(abandoned){fail("stale shell output")};fail("stale shell opened")}catch(_:java.io.IOException){}
                assertEquals(0,f.shells.get())
                val ticket=c.reserveShell()
                val worker=Thread{runCatching{c.runShell(ticket){chunk->synchronized(text){text.append(chunk);if(text.contains("owned-ready"))ready.countDown();if(text.contains("owned-reply:fixture"))reply.countDown()}}}}.apply{isDaemon=true;start()}
                assertTrue(ready.await(5,TimeUnit.SECONDS));assertEquals(1,f.shells.get());assertNull(f.command.get())
                c.send("fixture\n");assertTrue(reply.await(5,TimeUnit.SECONDS));assertEquals("fixture",f.command.get())
                owner.close();worker.join(3000);assertFalse(worker.isAlive)
            }finally{c.close()}
        }
    }
    @Test(timeout=30000) fun invalidPrivateKeyCannotFallBackToPasswordOrNetwork(){
        fixture().use{f->
            val owner=lease(f);val key="invalid owned key".toByteArray();val c=client(f,owner,key){fail("invalid key reached server");false}
            try{try{c.connect();fail("invalid key accepted")}catch(_:Exception){};assertFalse(c.connected);assertEquals(0,f.auth.get());assertFalse(owner.valid());assertTrue(key.all{it==0.toByte()})}finally{c.close()}
        }
    }
}
