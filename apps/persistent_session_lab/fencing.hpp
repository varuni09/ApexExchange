#pragma once
#include <sys/file.h>
#include <sys/prctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <signal.h>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string>
#include <chrono>
#include <iostream>
// Linux, single host, cooperative processes under one supervisor.
class ProcessFence {
    std::string root_;
    int active_=-1;
    unsigned node_=0;
    std::chrono::steady_clock::time_point last_{};
    static std::string env(const char* key){const char* v=std::getenv(key);if(!v||!*v)throw std::runtime_error(std::string("missing fence setting: ")+key);return v;}
    std::string epoch()const{std::ifstream f(root_+"/fence.epoch",std::ios::binary);std::string s((std::istreambuf_iterator<char>(f)),{});if(!f.is_open()||(s!="1 1\n"&&s!="2 2\n"))throw std::runtime_error("invalid fence epoch");return s;}
    void activate(const char* expected){
        if(active_!=-1||epoch()!=expected)throw std::runtime_error("stale fence epoch");
        int fd=::open((root_+"/active.lock").c_str(),O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);
        if(fd<0)throw std::runtime_error("active lock open");
        if(::flock(fd,LOCK_EX|LOCK_NB)!=0){::close(fd);throw std::runtime_error("active publisher already exists");}
        active_=fd;
        if(epoch()!=expected)throw std::runtime_error("fence epoch changed");
    }
public:
    ProcessFence(){
        auto parent=env("APEX_FENCE_PARENT");auto expected=std::to_string(::getppid());
        if(parent!=expected||::prctl(PR_SET_PDEATHSIG,SIGKILL)!=0||parent!=std::to_string(::getppid()))throw std::runtime_error("fence supervisor absent");
        root_=env("APEX_FENCE_ROOT");auto node=env("APEX_FENCE_NODE");auto role=env("APEX_REPLICA_ROLE");
        if(node=="1"&&role=="primary"){node_=1;activate("1 1\n");}
        else if(node=="2"&&role=="standby"&&epoch()=="1 1\n")node_=2;
        else throw std::runtime_error("stale or invalid fenced startup");
    }
    ~ProcessFence(){if(active_>=0)::close(active_);}
    ProcessFence(const ProcessFence&)=delete;
    ProcessFence& operator=(const ProcessFence&)=delete;
    bool promote(){if(node_!=2||epoch()!="2 2\n")return false;activate("2 2\n");return true;}
    bool replication_allowed()const{return node_==2&&epoch()=="1 1\n";}
    void heartbeat(){auto now=std::chrono::steady_clock::now();if(now-last_>=std::chrono::milliseconds(100)){std::cout<<"HEARTBEAT\n"<<std::flush;last_=now;}}
};
