#include "LibertyMusesCollaboration.h"
#include <cassert>
#include <iostream>
using namespace liberty::muses;
int main(){
    int count=0;
    for(int i=0;i<4;++i){
        const auto style=CollaborationStyle(i);
        assert(validCollaborationStyle(style));
        const auto a=suggestCollaborationInstruments(style),b=suggestCollaborationInstruments(style);
        for(size_t k=0;k<4;++k){
            assert(a[k].part==k&&a[k].muse==Muse::Nexus);
            assert(a[k].primary==b[k].primary&&a[k].alternate==b[k].alternate);
            assert(a[k].primary!=a[k].alternate);
            assert(unsigned(a[k].primary)<=unsigned(InstrumentFamily::Pluck)&&unsigned(a[k].alternate)<=unsigned(InstrumentFamily::Pluck));
            if(k==2)assert(a[k].primary==InstrumentFamily::ElectricBass||a[k].primary==InstrumentFamily::SynthBass||a[k].primary==InstrumentFamily::AcousticBass);
            ++count;
        }
    }
    assert(!validCollaborationStyle(CollaborationStyle(99)));
    std::cout<<"MUSES NEXUS: "<<count<<" part-specific advisory instrument pairs passed\n";
}
