#pragma once
#include <QFile>
#include <QtEndian>

// Read only GGUF metadata, never tensors. Secondary shards often omit the
// general.* fields. Compare fields that are present, and reject contradictions.
namespace GgufSplit {
struct Header {
    quint32 version=0;
    quint64 tensors=0;
    qint64 index=-1,count=-1,total=-1;
    QByteArray architecture,revision;
};

class Reader {
    QFile file;
    bool little=true, valid=true;
    qint64 left=0;
    static constexpr qint64 limit=64LL*1024*1024;
    static constexpr quint32 width[]={1,1,2,2,4,4,4,1,0,0,8,8,8};
    quint64 number(int size) {
        uchar buf[8];
        if (!valid || size<=0 || left<size || file.read(reinterpret_cast<char *>(buf),size)!=size) {
            valid=false;
            return 0;
        }
        left-=size;
        quint64 result=0;
        for (int i=0;i<size;++i) result=(result<<8)|buf[little?size-1-i:i];
        return result;
    }
    QByteArray text() {
        const auto n=number(8);
        if (!valid || n>4096 || n>quint64(left)) {valid=false;return {};}
        left-=n;
        auto bytes=file.read(qint64(n));
        if (quint64(bytes.size())!=n) valid=false;
        return bytes;
    }
    void skip(quint64 n) {
        if (!valid || n>quint64(left) || file.skip(qint64(n))!=qint64(n)) valid=false;
        else left-=n;
    }
    void skipValue(quint64 type) {
        quint64 length=1;
        if (type==9) {type=number(4);length=number(8);}
        if (!valid || type>=13 || type==9) {valid=false;return;}
        if (type==8) {
            if (length>2000000 || length>quint64(left)/8) {valid=false;return;}
            for (quint64 i=0;i<length && valid;++i) skip(number(8));
        } else if (length<=quint64(left)/width[type]) skip(length*width[type]);
        else valid=false;
    }
  public:
    bool read(const QString &name,Header &out) {
        file.setFileName(name);
        if (!file.open(QIODevice::ReadOnly) || file.size()<24 || file.read(4)!="GGUF") return false;
        left=qMin(limit,file.size()-4);
        out.version=quint32(number(4));
        if (out.version==qbswap(quint32(3))) { little=false; out.version=3; }
        if (out.version!=2 && out.version!=3) return false;
        out.tensors=number(8);
        const auto fields=number(8);
        if (fields>65536 || out.tensors>10000000) return false;
        for (quint64 i=0;i<fields && valid;++i) {
            const auto key=text();
            const auto type=number(4);
            if (key=="split.no" || key=="split.count" || key=="split.tensors.count") {
                if (type>=13 || !width[type] || type==6 || type==7 || type==12) return false;
                auto &v=key=="split.no"?out.index:key=="split.count"?out.count:out.total;
                if (v!=-1) return false;
                const auto n=number(width[type]);
                if (n>10000000) return false;
                v=qint64(n);
            } else if (type==8 && (key=="general.architecture" || key=="general.version")) {
                auto &v=key=="general.architecture"?out.architecture:out.revision;
                if (!v.isEmpty()) return false;
                v=text();
            } else skipValue(type);
        }
        return valid;
    }
};

inline bool compatible(const QString &first,const QString &second) {
    Header a,b;
    if (!Reader().read(first,a) || !Reader().read(second,b) || a.version!=b.version) return false;
    const auto total=qint64(a.tensors+b.tensors);
    return (a.index<0 || a.index==0) && (b.index<0 || b.index==1)
        && (a.count<0 || a.count==2) && (b.count<0 || b.count==2)
        && (a.total<0 || a.total==total) && (b.total<0 || b.total==total)
        && (a.architecture.isEmpty() || b.architecture.isEmpty() || a.architecture==b.architecture)
        && (a.revision.isEmpty() || b.revision.isEmpty() || a.revision==b.revision);
}
}
