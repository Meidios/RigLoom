#pragma once
#include "Chain.h"
#include <map>
#include <set>

namespace vstools {
struct SnapshotValue {
    String type;
    double x=0,y=0;
};
using SnapshotValues=std::map<String,SnapshotValue>;

inline SnapshotValues captureSnapshotValues(const var& controls){
    SnapshotValues values;
    for(int i=0;i<controls.size();++i){
        const auto& c=controls[i];
        if(c["buttonMode"].toString()=="trigger")continue;
        const double lo=c["min"],span=double(c["max"])-lo;
        const bool vector=c["type"].toString()=="vector";
        values.emplace(c["id"].toString(),SnapshotValue{c["type"].toString(),(double(c["value"])-lo)/span,
            vector?(double(c["y"])-lo)/span:0.});
    }
    return values;
}

struct PanelSnapshot {String id,name;SnapshotValues values;};
class PanelSnapshots {
public:
    std::vector<PanelSnapshot> rows;
    String active;
    int find(const String& id) const {
        for(size_t i=0;i<rows.size();++i)if(rows[i].id==id)return (int)i;
        return -1;
    }
    String nextName() const {
        for(int n=1;;++n){
            const auto name="Snapshot "+String(n);
            if(std::none_of(rows.begin(),rows.end(),[&](const auto& r){return r.name==name;}))return name;
        }
    }
    bool matches(const SnapshotValues& current) const {
        const auto at=find(active);if(at<0)return false;
        const auto& saved=rows[(size_t)at].values;
        if(saved.size()!=current.size())return false;
        auto old=saved.begin();
        for(const auto& [id,v]:current){
            if(id!=old->first||v.type!=old->second.type||std::abs(v.x-old->second.x)>1.e-6||std::abs(v.y-old->second.y)>1.e-6)return false;
            ++old;
        }
        return true;
    }
    void write(XmlElement& doc,double ms) const {
        doc.removeAttribute("rigLoomSnapshots");
        if(rows.empty() && ms==0.)return;
        Array<var> list;
        for(const auto& r:rows){
            Array<var> values;
            for(const auto& [id,v]:r.values){
                auto item=object({{"id",id},{"type",v.type},{"x",v.x}});
                if(v.type=="vector")item.getDynamicObject()->setProperty("y",v.y);
                values.add(item);
            }
            list.add(object({{"id",r.id},{"name",r.name},{"values",values}}));
        }
        doc.setAttribute("rigLoomSnapshots",JSON::toString(object({{"rows",list},{"active",active},{"transitionMs",ms}}),true));
    }
    static PanelSnapshots read(const XmlElement& doc,double& ms){
        PanelSnapshots bank;ms=0.;
        if(!doc.hasAttribute("rigLoomSnapshots"))return bank;
        const auto data=JSON::parse(doc.getStringAttribute("rigLoomSnapshots"));
        auto numeric=[](const var& v){return (v.isInt()||v.isInt64()||v.isDouble())&&std::isfinite(double(v));};
        ms=data["transitionMs"];require(data["rows"].isArray()&&numeric(data["transitionMs"])&&ms>=0.&&ms<=10000.,"Invalid Snapshot bank.");
        std::set<String> ids;
        for(const auto& item:*data["rows"].getArray()){
            PanelSnapshot row{item["id"].toString(),item["name"].toString().trim(),{}};
            require(row.id.isNotEmpty()&&ids.insert(row.id).second&&row.name.isNotEmpty()&&item["values"].isArray(),"Invalid Snapshot entry.");
            for(const auto& saved:*item["values"].getArray()){
                auto id=saved["id"].toString(),type=saved["type"].toString();
                const double x=saved["x"],y=saved["y"];
                require(id.isNotEmpty()&&(type=="slider"||type=="knob"||type=="button"||type=="vector")&&
                    numeric(saved["x"])&&x>=0.&&x<=1.&&(type!="vector"||(numeric(saved["y"])&&y>=0.&&y<=1.))&&
                    row.values.emplace(id,SnapshotValue{type,x,y}).second,"Invalid saved control value.");
            }
            bank.rows.push_back(std::move(row));
        }
        bank.active=data["active"].toString();
        require(bank.active.isEmpty()||bank.find(bank.active)>=0,"Invalid active Snapshot.");
        return bank;
    }
};
}
