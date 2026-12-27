#include "contour/ftp_listing.hpp"
#include <iostream>
#include <stdexcept>
using namespace contour;
int main(){unsigned n=0;try{auto need=[&](bool ok,const char* why){++n;if(!ok)throw std::runtime_error(why);};auto reject=[&](auto fn,const char* why){bool bad=false;try{fn();}catch(...){bad=true;}need(bad,why);};
 auto a=parse_ftp_listing("type=cdir; .\r\ntype=pdir; ..\r\ntype=file;size=14; a b.txt\r\ntype=dir; folder\r\ntype=OS.unix=slink; link\r\ntype=file; bad/name\r\n","/home",true);
 need(a.entries.size()==2&&a.skipped==4&&a.entries[0].directory&&a.entries[1].name=="a b.txt"&&a.entries[1].bytes==14,"MLSD type, bytes and filtering");
 need(a.entries[1].path=="/home/a b.txt","Path anchored");
 auto b=parse_ftp_listing("drwxr-xr-x 2 owner group 4096 Jan 12 2026 folder\r\n-rw-r--r-- 1 owner group 123 Feb 3 12:30 file with spaces\r\nlrwxrwxrwx 1 owner group 4 Mar 2 2026 link -> /tmp\r\n12-20-26  09:15PM  <DIR>          DOS Folder\r\n12-20-26  09:15PM       42 DOS File\r\n","/",false);
 need(b.entries.size()==4&&b.skipped==1,"UNIX/DOS fallback and no symlinks");
 need(ftp_encoded_path("/home/a b%#.txt",false)=="/home/a%20b%25%23.txt","URL quoting");
 need(ftp_encoded_path("/home/Ева",true)=="/home/%D0%95%D0%B2%D0%B0/","UTF8 URL quoting");
 need(ftp_relative_command_path("/home/file")=="home/file","relative login root");
 reject([]{ftp_relative_command_path("/");},"root operation blocked");reject([]{ftp_encoded_path("/../x",false);},"traversal");
 auto invalid=parse_ftp_listing("type=file; bad\rname\n", "/",true);need(invalid.entries.empty(),"control injection");
 std::cout<<n<<" FTP listing/path checks passed\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}}
