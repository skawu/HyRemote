// HyRemote #1008: read-only Linux field evidence collector. C++17, no Qt.
#include <cerrno>
#include <csignal>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <sys/file.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <vector>

namespace {
using U = unsigned long long;
using S = std::string;
volatile sig_atomic_t stopped = 0;
void stop(int) { stopped = 1; }
void need(bool b, const S& s) { if (!b) throw std::runtime_error(s); }
U num(const S& s, int base = 10) {
    size_t p = 0;
    need(!s.empty() && s[0] != '-', "invalid number");
    U v = std::stoull(s, &p, base);
    need(p == s.size(), "invalid number: " + s);
    return v;
}
U ns(clockid_t c) {
    timespec t{};
    need(clock_gettime(c, &t) == 0, "clock failed");
    return U(t.tv_sec) * 1000000000ULL + U(t.tv_nsec);
}
S read(const S& p) {
    std::ifstream f(p);
    need(bool(f), "cannot read " + p);
    std::ostringstream s;
    s << f.rdbuf();
    need(!f.bad(), "read failed " + p);
    return s.str();
}
std::vector<S> words(const S& s) {
    std::istringstream in(s); std::vector<S> w; S x;
    while (in >> x) w.push_back(x);
    return w;
}
std::map<S, U> fields(const S& p, const std::set<S>& keys) {
    std::map<S,U> r; std::istringstream in(read(p)); S l;
    while (std::getline(in,l)) {
        auto q = l.find(':');
        if (q == S::npos || !keys.count(l.substr(0,q))) continue;
        auto w = words(l.substr(q+1)); need(!w.empty(), "empty field");
        r[l.substr(0,q)] = num(w[0]);
    }
    need(r.size() == keys.size(), "required field missing: " + p);
    return r;
}
std::set<S> sockets(const S& p) {
    DIR* d = opendir(p.c_str()); need(d != nullptr, "cannot open " + p);
    std::set<S> s;
    while (auto* e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        char b[256]; auto n = readlink((p+"/"+e->d_name).c_str(), b, sizeof(b)-1);
        if (n < 0) {
            if (errno == ENOENT) continue;
            int err = errno; closedir(d);
            throw std::runtime_error(S("readlink failed: ")+strerror(err));
        }
        b[n] = 0; S x = b;
        if (x.compare(0,8,"socket:[") == 0 && x.back() == ']') s.insert(x.substr(8,x.size()-9));
    }
    closedir(d); return s;
}
struct Net { U listen=0, established=0, sendq=0, foreign=0; };
Net network(const S& p, U port) {
    Net n; auto fd = sockets(p+"/fd");
    for (const S& suffix : {S("/net/tcp"), S("/net/tcp6")}) {
        S path = p+suffix;
        if (suffix == "/net/tcp6" && access(path.c_str(),F_OK) != 0 && errno == ENOENT) continue;
        std::istringstream in(read(path)); S l; std::getline(in,l);
        while (std::getline(in,l)) {
            auto w=words(l); need(w.size()>=10, "malformed TCP row");
            auto q=w[1].rfind(':'); need(q!=S::npos,"malformed TCP port");
            if (num(w[1].substr(q+1),16)!=port || (w[3]!="01" && w[3]!="0A")) continue;
            if (!fd.count(w[9])) { ++n.foreign; continue; }
            if (w[3]=="0A") ++n.listen;
            else { ++n.established; q=w[4].find(':'); need(q!=S::npos,"malformed TCP queue"); n.sendq+=num(w[4].substr(0,q),16); }
        }
    }
    return n;
}
struct Phase { S id; U seconds, viewers; bool native; };
const std::vector<Phase> phases = {
    {"R0_FIXED",60,0,true},{"R0_NAV",60,0,true},{"R0_RETURN",60,0,true},
    {"A1_IDLE",60,0,false},{"A1_FIXED1",120,1,false},{"A1_POST1",60,0,false},
    {"A1_NAV",60,1,false},{"A1_RETURN",60,1,false},{"A1_NAVPOST",60,0,false},
    {"B_IDLE",60,0,false},{"B_FIXED1",120,1,false},{"B_POST1",60,0,false},
    {"B_FIXED2",120,1,false},{"B_POST2",60,0,false},{"B_FIXED3",120,1,false},
    {"B_POST3",60,0,false},{"B_NAV",60,1,false},{"B_RETURN",60,1,false},{"B_NAVPOST",60,0,false},
    {"A2_IDLE",60,0,false},{"A2_FIXED1",120,1,false},{"A2_POST1",60,0,false}
};
const Phase& phase(const S& id) {
    for (const auto& p:phases) if (p.id==id) return p;
    throw std::runtime_error("unknown phase: "+id);
}
void mapcheck(const S& p, bool native) {
    S m=read(p+"/maps"); bool r=m.find("libHyRemoteRemoteAccess")!=S::npos;
    bool g=m.find("libqhyremote")!=S::npos;
    need(native?(!r&&!g):(r&&g),"Runtime/Generic plugin mapping mismatch");
}
struct Sample { U t,start,u,s,rss,pss,anon,dirty,threads,real,boot,begin,end; Net tcp; std::vector<S> cpu; };
Sample sample(const S& p, U port, const Phase& ph) {
    Sample r{}; r.begin=ns(CLOCK_MONOTONIC);
    S stat=read(p+"/stat"); auto pos=stat.rfind(") "); need(pos!=S::npos,"invalid proc stat");
    auto w=words(stat.substr(pos+2)); need(w.size()>19 && w[0]!="Z" && w[0]!="X", "process exited/invalid stat");
    r.u=num(w[11]);r.s=num(w[12]);r.start=num(w[19]);
    auto m=fields(p+"/smaps_rollup",{"Rss","Pss","Private_Dirty"});
    auto st=fields(p+"/status",{"RssAnon","Threads"});
    r.rss=m.at("Rss");r.pss=m.at("Pss");r.dirty=m.at("Private_Dirty");r.anon=st.at("RssAnon");r.threads=st.at("Threads");
    r.tcp=network(p,port);
    need(r.tcp.foreign==0,"foreign same-port socket");
    need(r.tcp.established==ph.viewers,"Viewer count mismatch: "+std::to_string(r.tcp.established));
    need(ph.native?r.tcp.listen==0:r.tcp.listen>0,"listener mismatch");
    S sys=read("/proc/stat"); r.cpu=words(sys.substr(0,sys.find('\n')));
    need(r.cpu.size()>=9&&r.cpu[0]=="cpu","invalid system CPU row"); r.cpu.erase(r.cpu.begin());
    for (auto& x:r.cpu) (void)num(x);
    r.real=ns(CLOCK_REALTIME);r.boot=ns(CLOCK_BOOTTIME);r.end=ns(CLOCK_MONOTONIC);
    need(r.end-r.begin<=500000000ULL,"sampling exceeds 500ms");
    r.t=r.begin+(r.end-r.begin)/2;
    return r;
}
void output(std::ostream& o,const Sample& r,const Phase& p,U pid,U hz,U i) {
    o<<"{\"phase\":\""<<p.id<<"\",\"seq\":"<<i<<",\"pid\":"<<pid<<",\"start_ticks\":"<<r.start
     <<",\"monotonic_ns\":"<<r.t<<",\"sample_begin_ns\":"<<r.begin<<",\"sample_end_ns\":"<<r.end
     <<",\"realtime_ns\":"<<r.real<<",\"boottime_ns\":"<<r.boot<<",\"clk_tck\":"<<hz
     <<",\"utime_ticks\":"<<r.u<<",\"stime_ticks\":"<<r.s<<",\"rss_kib\":"<<r.rss
     <<",\"pss_kib\":"<<r.pss<<",\"rss_anon_kib\":"<<r.anon<<",\"private_dirty_kib\":"<<r.dirty
     <<",\"threads\":"<<r.threads<<",\"viewers\":"<<r.tcp.established<<",\"listeners\":"<<r.tcp.listen
     <<",\"sendq_bytes\":"<<r.tcp.sendq<<",\"system_cpu_ticks\":[";
    for (size_t j=0;j<r.cpu.size();++j) o<<(j?",":"")<<r.cpu[j];
    o<<"]}\n";o.flush();need(bool(o),"evidence write failed");
}
bool absent(const S& p) { return access(p.c_str(),F_OK)!=0 && errno==ENOENT; }
void write_new(const S& p,const S& s) {
    need(absent(p),"evidence exists: "+p);std::ofstream f(p);need(bool(f),"cannot create "+p);
    f<<s;f.flush();need(bool(f),"write failed "+p);
}
void sleep_until(U t) {
    timespec d{time_t(t/1000000000ULL),long(t%1000000000ULL)};
    while(!stopped) {int rc=clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&d,nullptr);if(!rc)return;if(rc!=EINTR)throw std::runtime_error("clock_nanosleep failed");}
    throw std::runtime_error("interrupted");
}
struct Lock {
    int fd;
    explicit Lock(const S& p):fd(open(p.c_str(),O_CREAT|O_RDWR,0600)) {
        need(fd>=0,"cannot open collection lock");
        if(flock(fd,LOCK_EX|LOCK_NB)!=0){close(fd);throw std::runtime_error("another stage running");}
    }
    ~Lock(){close(fd);}
};
} // namespace
int main(int argc,char**argv) {
    std::signal(SIGINT,stop);std::signal(SIGTERM,stop);
    try {
        if (argc==2 && S(argv[1])=="--version") {std::cout<<"hyfieldcollect 1.0\n";return 0;}
        if (argc==2 && S(argv[1])=="--clock") {std::cout<<ns(CLOCK_MONOTONIC)<<" "<<ns(CLOCK_REALTIME)<<"\n";return 0;}
        need(argc==6,"usage: hyfieldcollect check|stage PID RFB_PORT PHASE OUTPUT_DIR");
        S cmd=argv[1];need(cmd=="check"||cmd=="stage","invalid command");
        U pid=num(argv[2]),port=num(argv[3]);need(pid>1&&port>0&&port<=65535,"invalid PID/port");
        const auto ph=phase(argv[4]);S out=argv[5],p="/proc/"+std::to_string(pid);
        // Default SIGALRM terminates even if a procfs read or filesystem I/O stalls.
        alarm(cmd=="check" ? 5U : static_cast<unsigned>(ph.seconds+10));
        long hz=sysconf(_SC_CLK_TCK);need(hz>0,"CLK_TCK unavailable");
        mapcheck(p,ph.native);
        if(cmd=="check"){auto r=sample(p,port,ph);output(std::cout,r,ph,pid,U(hz),0);return 0;}
        struct stat st{};need(stat(out.c_str(),&st)==0&&S_ISDIR(st.st_mode),"output directory missing");
        Lock lock(out+"/.collect.lock");
        S base=out+"/"+ph.id,part=base+".partial.jsonl",final=base+".jsonl";
        need(absent(final)&&absent(part),"phase evidence exists; do not overwrite/retry");
        S arm=ph.id.substr(0,ph.id.find('_')),identity=out+"/"+arm+".identity";
        bool initial=true;
        for(const auto& prior:phases) {
            if(prior.id==ph.id)break;
            // Enforce the complete experiment's ordering; do not silently skip an arm.
            need(!absent(out+"/"+prior.id+".jsonl"),"previous phase missing: "+prior.id);
            if(prior.id.substr(0,prior.id.find('_'))==arm) initial=false;
        }
        auto first=sample(p,port,ph);
        S ident=std::to_string(pid)+" "+std::to_string(first.start)+" "+std::to_string(port)+"\n";
        if(initial)write_new(identity,ident);else need(read(identity)==ident,"arm PID/start/port changed");
        std::ofstream f(part);need(bool(f),"cannot open evidence");
        std::cout<<"BEGIN "<<ph.id<<" seconds="<<ph.seconds<<" viewers="<<ph.viewers<<"\n"<<std::flush;
        output(f,first,ph,pid,U(hz),0);Sample prev=first;U i=1;
        while(prev.t-first.t<ph.seconds*1000000000ULL) {
            need(!stopped,"interrupted");sleep_until(first.begin+i*1000000000ULL);
            auto r=sample(p,port,ph);
            need(r.start==first.start,"PID reused");need(r.t>prev.t&&r.t-prev.t<=2000000000ULL,"sample gap >2s");
            need(r.t-first.t<=(ph.seconds+3)*1000000000ULL,"phase deadline exceeded");
            need(r.u>=prev.u&&r.s>=prev.s,"CPU counter reversed");
            output(f,r,ph,pid,U(hz),i);prev=r;
            if(i%15==0)std::cout<<"PROGRESS "<<ph.id<<" "<<i<<" samples\n"<<std::flush;
            ++i;
        }
        mapcheck(p,ph.native);need(!stopped,"interrupted");f.close();need(bool(f),"close failed");
        need(rename(part.c_str(),final.c_str())==0,"cannot finalize evidence");
        std::cout<<"PASS "<<ph.id<<" span_ns="<<prev.t-first.t<<" samples="<<i<<"\n";return 0;
    } catch(const std::exception& e) {std::cerr<<"BLOCKED/INVALID: "<<e.what()<<"\n";return 2;}
}
