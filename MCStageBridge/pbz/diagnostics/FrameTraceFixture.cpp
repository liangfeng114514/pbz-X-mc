#include "../src/StageFrameTrace.hpp"
#include <cassert>
#include <sstream>
#include <string>
#include <vector>

using namespace stage::frameaudit;
static std::vector<std::vector<std::string>> rows(const Trace& t){
    std::ostringstream csv;
    t.write(csv);
    std::istringstream data(csv.str());
    std::vector<std::vector<std::string>> result;
    for(std::string line;std::getline(data,line);){
        std::istringstream cols(line);
        std::vector<std::string> row;
        for(std::string cell;std::getline(cols,cell,',');)row.push_back(cell);
        assert(row.size()==47);
        result.push_back(row);
    }
    return result;
}

int main(){
    Trace t;
    t.begin(100,5000,2560,1440);
    t.present(100,Pulse::displayOnlyCandidate,5001,true,false,0,0,false);
    Attempt a;
    a.outcome=Outcome::submitted;a.view=77;
    t.attempt(100,a);
    a.outcome=Outcome::velocityUnknown;a.view=78;
    t.attempt(100,a);
    t.present(100,Pulse::sceneWork,5002,true,false,1,1,true);
    t.present(101,Pulse::displayOnlyCandidate,5003,true,false,0,0,false);
    t.gpu(5000,100,true,false,0,true,false); // resolved zero, not a missing query
    t.attempt(101,a);
    t.present(101,Pulse::sceneWork,5004,true,false,1,1,true);
    t.present(102,Pulse::uncertain,5005,true,true,0,0,false);
    a.outcome=Outcome::submitted;
    t.attempt(103,a); // snapshot can end during a submitted interval
    t.gpu(5000,103,false,true,0,false,false);
    t.disarm();
    t.gpu(5000,103,true,false,74,false,false); // post-stop readback excluded
    auto r=rows(t);
    assert(r.size()==7);
    assert(r[1][2]=="display_only_candidate"&&r[1][3].empty());
    assert(r[2][3]=="100"&&r[2][10]=="2560"&&r[2][12]=="2"&&r[2][13]=="submitted");
    assert(r[2][14]=="1"&&r[2][15]=="1"&&r[2][18]=="0"&&r[2][19]=="1"&&r[2][23]=="77");
    assert(r[3][2]=="display_only_candidate"&&r[3][3]=="100");
    assert(r[4][2]=="scene_work"&&r[4][3]=="101"&&r[4][13]=="velocity_unknown"&&r[4][18].empty());
    assert(r[5][2]=="uncertain"&&r[5][3]=="102"&&r[5][6]=="1"&&r[5][13]=="no_candidate");
    assert(r[6][2]=="unpresented"&&r[6][3]=="103"&&r[6][14]=="1"&&r[6][17]=="1"&&r[6][18].empty());
    t.begin(103,5100,1920,1080);
    t.attempt(103,a);
    t.gpu(5000,103,true,false,100,true,true); // same frame number, previous capture
    t.gpu(5100,103,false,false,0,false,true);
    t.present(103,Pulse::sceneWork,5101,false,false,1,1,true);
    r=rows(t);
    assert(r.size()==2&&r[1][15]=="0"&&r[1][16]=="1"&&r[1][18].empty());
    assert(r[1][20]=="1"&&r[1][10]=="1920");
    for(unsigned i=1;i<=4096;++i)t.present(103+i,Pulse::sceneWork,5101+i,false,false,1,1,true);
    assert(t.capReached()&&t.count()==4096&&!t.recording(104));
    assert(rows(t).size()==4097);
}
