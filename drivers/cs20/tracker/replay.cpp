#include "detection.hpp"

struct Recording {
    double k[4];
    bool rotate, mask, single;
    std::vector<double> times;
    std::ifstream raw;
    explicit Recording(const fs::path& dir): raw(dir/"depth.u16le",std::ios::binary) {
        std::map<std::string,std::string> meta;
        std::ifstream camera(dir/"camera.txt"), csv(dir/"frames.csv");
        std::string s;
        while(std::getline(camera,s)){
            auto p=s.find('=');
            if(p!=s.npos) meta[s.substr(0,p)]=s.substr(p+1);
        }
        if(meta["width"]!="320" || meta["height"]!="240" ||
           meta["format"]!="uint16le row-major" || meta["intrinsics_available"]!="1")
            throw std::runtime_error("Expected calibrated 320x240 CS20 recording");
        int i=0;
        for(auto key:{"fx","fy","cx","cy"}){
            double x=std::stod(meta.at(key));
            if(!std::isfinite(x)||x<=0) throw std::runtime_error("Invalid intrinsics");
            k[i++]=x;
        }
        // Upright image, MATLAB one-based pixel centres.
        // Older recordings did not store the camera variant.
        single = meta["cs20_frequency"] == "single" ||
                 (meta["cs20_frequency"].empty() && std::getenv("CS20_REPLAY_SINGLE") &&
                  std::string(std::getenv("CS20_REPLAY_SINGLE")) == "1");
        rotate = meta["tracker_rotation_deg"] != "0";
        mask = meta["tracker_mask_mm"] == "180 1500";
        if (rotate) { k[2]=W+1-k[2]; k[3]=H+1-k[3]; }
        std::getline(csv,s);
        if(s.find("frame,host_seconds,")!=0) throw std::runtime_error("Missing frame timing");
        while(std::getline(csv,s)){
            std::istringstream row(s);
            size_t n; char comma; double t;
            if(!(row>>n>>comma>>t)||comma!=','||n!=times.size()||!std::isfinite(t)||
               (!times.empty() && t<=times.back())) throw std::runtime_error("Invalid frame timing");
            times.push_back(t);
        }
        if(!raw||times.empty()||fs::file_size(dir/"depth.u16le")!=times.size()*W*H*2)
            throw std::runtime_error("Depth size and frame table disagree");
    }
};

int main(int argc,char** argv) try {
    if(argc<3 || argc>6 || argc==5 || (argc==6 && std::string(argv[3])!="--snapshot") || std::string(argv[1])!="--replay" ||
       (argc==4 && std::string(argv[3])!="--csv"))
        throw std::runtime_error("Usage: cs20_tracker --replay DIRECTORY [--csv | --snapshot FRAME FILE.png]");
    Recording rec(argv[2]);
    const Gates gates = Gates::fromEnvironment();
    size_t frame=argc==6?std::stoul(argv[4]):0;
    if(argc==6 && (!frame || frame>rec.times.size() || fs::exists(argv[5])))
        throw std::runtime_error("Specify a valid one-based frame and new PNG filename");
    bool csv=argc==4, paused=false, reset=false;
    Clock::time_point lastFlip{};
    cv::Mat depth(H,W,CV_16U);
    std::cout<<std::setprecision(17);
    double total=0;
    for(size_t n=0;n<rec.times.size();){
        auto start=Clock::now();
        if(!rec.raw.read(reinterpret_cast<char*>(depth.data),W*H*2))
            throw std::runtime_error("Short depth read");
        double ms;
        if (rec.mask) depth.setTo(0, (depth < 180) | (depth > 1500));
        auto r=detect(depth,rec.k,n==0 || reset,ms,rec.rotate,rec.single,gates);
        reset=false;
        total+=ms;
        if(csv){r.dump(); ++n; continue;}
        if(frame && frame!=n+1){++n; continue;}
        bool last=n+1==rec.times.size();
        double dt=last?0:rec.times[n+1]-rec.times[n];
        auto title=cv::format("CS20 %zu / %zu   %.3f s   %.1f fps   %.2f ms   %d deg",
                              n+1,rec.times.size(),rec.times[n],last?0:1/dt,ms,rec.rotate?180:0);
        auto view=r.display(depth,rec.k,title);
        if(frame) return cv::imwrite(argv[5],view)?0:1;
        cv::imshow("CS20",view);
        ++n;
        for(;;){
            double elapsed=std::chrono::duration<double>(Clock::now()-start).count();
            int key=cv::waitKey(paused||last?50:std::clamp(int(1000*(dt-elapsed)),1,50));
            if(key=='q'||key==27||cv::getWindowProperty("CS20",cv::WND_PROP_VISIBLE)<1) return 0;
            if(key=='f'||key=='F'){
                auto now=Clock::now();
                bool repeat=now-lastFlip<std::chrono::milliseconds(750);
                lastFlip=now;
                if(repeat) continue;
                rec.rotate=!rec.rotate;
                rec.k[2]=W+1-rec.k[2];
                rec.k[3]=H+1-rec.k[3];
                // Re-read native pixels so flipping works even paused at the last frame.
                --n;
                rec.raw.seekg(static_cast<std::streamoff>(n)*W*H*2);
                reset=true;
                break;
            }
            if(key=='r'){rec.raw.seekg(0); n=0; paused=false; break;}
            if(key==' ' ) paused=!paused;
            if(key=='n'&&!last){paused=true; break;}
            if(!paused&&!last&&std::chrono::duration<double>(Clock::now()-start).count()>=dt) break;
        }
    }
    std::cerr<<rec.times.size()<<" frames, mean detection "<<total/rec.times.size()<<" ms\n";
} catch(const std::exception& e){
    std::cerr<<e.what()<<'\n';
    return 1;
}
