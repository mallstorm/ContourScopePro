package ms.contour.scope;

import org.json.JSONArray;
import org.json.JSONObject;
import javax.net.ssl.SSLParameters;
import javax.net.ssl.SSLSocket;
import javax.net.ssl.SSLSocketFactory;
import java.io.ByteArrayOutputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.nio.charset.StandardCharsets;
import java.util.UUID;

/** Private health inlet: only authenticated 443 control hosts, exact selected outbound, no fallback. */
final class XrayHealthEndpoint {
    static final String TAG = "contour-health-probe";
    static final String DENY = "contour-health-deny";
    static final String[] HOSTS = {"www.gstatic.com", "cp.cloudflare.com"};
    final int port;
    private final String user, pass;

    XrayHealthEndpoint(int port, String user, String pass) {
        if (port <= 0 || port > 65535 || user.isEmpty() || pass.isEmpty() || user.length() > 255 || pass.length() > 255)
            throw new IllegalArgumentException("Invalid private probe inlet");
        this.port=port;this.user=user;this.pass=pass;
    }

    static XrayHealthEndpoint allocate() throws IOException {
        try (ServerSocket s = new ServerSocket(0,1,InetAddress.getByName("127.0.0.1"))) {
            return new XrayHealthEndpoint(s.getLocalPort(), UUID.randomUUID().toString(), UUID.randomUUID().toString());
        }
    }

    String attach(String config) throws Exception {
        JSONObject root=new JSONObject(config);
        JSONArray in=root.getJSONArray("inbounds"), out=root.getJSONArray("outbounds");
        JSONObject routing=root.getJSONObject("routing");JSONArray old=routing.getJSONArray("rules");
        String selected=XrayConfigBuilder.selectedExit(old);
        boolean found=false;
        for(int i=0;i<out.length();i++) {
            JSONObject item=out.getJSONObject(i);
            if(DENY.equals(item.optString("tag"))) throw new IllegalArgumentException("Reserved health outbound tag");
            if(selected.equals(item.optString("tag"))) {
                String protocol=item.optString("protocol");
                found=!protocol.isEmpty() && !"blackhole".equals(protocol) && !"dns".equals(protocol);
            }
        }
        if(!found)throw new IllegalArgumentException("Selected Xray exit unavailable");
        for(int i=0;i<in.length();i++) {
            JSONObject item=in.getJSONObject(i);
            if(TAG.equals(item.optString("tag")) || item.optInt("port")==port)throw new IllegalArgumentException("Health inlet collision");
        }
        in.put(new JSONObject().put("tag",TAG).put("listen","127.0.0.1").put("port",port).put("protocol","socks")
            .put("settings",new JSONObject().put("auth","password").put("udp",false)
                .put("accounts",new JSONArray().put(new JSONObject().put("user",user).put("pass",pass)))));
        out.put(new JSONObject().put("tag",DENY).put("protocol","blackhole"));
        JSONArray domains=new JSONArray();for(String name:HOSTS)domains.put("full:"+name);
        JSONArray tags=new JSONArray().put(TAG);
        JSONArray rules=new JSONArray().put(new JSONObject().put("type","field").put("inboundTag",tags)
            .put("domain",domains).put("port","443").put("network","tcp").put("outboundTag",selected));
        // All other destinations on this inlet are refused; existing user rules untouched.
        rules.put(new JSONObject().put("type","field").put("inboundTag",tags).put("outboundTag",DENY));
        for(int i=0;i<old.length();i++)rules.put(old.get(i));
        routing.put("rules",rules);
        return root.toString();
    }

    static boolean targetAllowed(String host) {
        for(String value:HOSTS)if(value.equals(host))return true;
        return false;
    }

    /** RFC 1929 authentication must be negotiated; no unauthenticated fallback. */
    void socksConnect(Socket socket,String host,int targetPort) throws Exception {
        InputStream in=socket.getInputStream();OutputStream out=socket.getOutputStream();
        out.write(new byte[]{5,1,2});out.flush();
        byte[] greeting=readExact(in,2);
        if(greeting[0]!=5 || greeting[1]!=2)throw new IOException("Private SOCKS authentication required");
        byte[] u=user.getBytes(StandardCharsets.US_ASCII),p=pass.getBytes(StandardCharsets.US_ASCII);
        ByteArrayOutputStream auth=new ByteArrayOutputStream();auth.write(1);auth.write(u.length);auth.write(u);auth.write(p.length);auth.write(p);
        out.write(auth.toByteArray());out.flush();
        byte[] reply=readExact(in,2);
        if(reply[0]!=1 || reply[1]!=0)throw new IOException("Private SOCKS authentication failed");
        byte[] name=host.getBytes(StandardCharsets.US_ASCII);
        if(name.length==0 || name.length>255 || targetPort<1 || targetPort>65535)throw new IllegalArgumentException("Invalid control target");
        ByteArrayOutputStream request=new ByteArrayOutputStream();request.write(new byte[]{5,1,0,3});request.write(name.length);request.write(name);
        request.write(targetPort>>>8);request.write(targetPort&255);
        out.write(request.toByteArray());out.flush();
        byte[] status=readExact(in,4);
        if(status[0]!=5 || status[1]!=0 || status[2]!=0)throw new IOException("Control SOCKS tunnel rejected");
        int length;
        switch(status[3]&255) {case 1:length=4;break;case 4:length=16;break;case 3:length=readExact(in,1)[0]&255;break;default:throw new IOException("Invalid reply address");}
        readExact(in,length+2);
    }

    /** A successful CONNECT alone isn't enough: authenticated HTTPS, complete 204 response headers. */
    static void verifyHttps(Socket raw,String host,int port,SSLSocketFactory factory,int timeoutMs) throws Exception {
        try(SSLSocket ssl=(SSLSocket)factory.createSocket(raw,host,port,false)) {
            ssl.setSoTimeout(timeoutMs);
            SSLParameters params=ssl.getSSLParameters();params.setEndpointIdentificationAlgorithm("HTTPS");ssl.setSSLParameters(params);
            ssl.startHandshake();
            ssl.getOutputStream().write(("GET /generate_204 HTTP/1.1\r\nHost: "+host+"\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
            ssl.getOutputStream().flush();
            require204(ssl.getInputStream());
        }
    }

    static void require204(InputStream in) throws IOException {
        ByteArrayOutputStream head=new ByteArrayOutputStream();int state=0;
        while(head.size()<8192) {
            int b=in.read();if(b<0)throw new EOFException("Incomplete HTTPS control response");
            head.write(b);
            if(b=='\r'&&(state==0||state==2))state++;
            else if(b=='\n'&&(state==1||state==3))state++;
            else state=b=='\r'?1:0;
            if(state==4) {
                String header=head.toString("ISO-8859-1");
                String line=header.substring(0,header.indexOf("\r\n"));
                if(!line.matches("HTTP/1\\.[01] 204(?:[ \\t][^\\r\\n]*)?"))throw new IOException("Expected HTTPS 204");
                return;
            }
        }
        throw new IOException("HTTPS control headers too large");
    }

    private static byte[] readExact(InputStream input,int length)throws IOException {
        byte[] data=new byte[length];int at=0;
        while(at<length){int n=input.read(data,at,length-at);if(n<0)throw new EOFException("Incomplete SOCKS reply");at+=n;}
        return data;
    }
}
