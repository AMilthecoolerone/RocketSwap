#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <stdexcept>
#include <cstring>

namespace rs::backend {
// Own clipboard bytes, never a live OLE data-object proxy. Republishing an OLE
// proxy and flushing it can recursively request data from the same clipboard.
class PresetClipboardSnapshot {
    struct Format { UINT id; std::vector<unsigned char> bytes; };
    std::vector<Format> formats_;
public:
    // Caller holds OpenClipboard throughout capture/restore.
    void CaptureOpen() {
        formats_.clear();size_t total=0;UINT id=0;
        while((id=EnumClipboardFormats(id))!=0) {
            if(id==CF_BITMAP||id==CF_ENHMETAFILE||id==CF_METAFILEPICT||id==CF_PALETTE||id==CF_OWNERDISPLAY)continue;
            HANDLE data=GetClipboardData(id);const SIZE_T size=data?GlobalSize(data):0;
            if(!size||size>64*1024*1024||total+size>64*1024*1024||formats_.size()>=256)continue;
            const auto* bytes=static_cast<const unsigned char*>(GlobalLock(data));if(!bytes)continue;
            try{formats_.push_back({id,std::vector<unsigned char>(bytes,bytes+size)});}catch(...){GlobalUnlock(data);throw;}
            GlobalUnlock(data);total+=size;
        }
    }
    bool RestoreOpen() const {
        // Allocate everything before clearing the clipboard so allocation failure
        // does not discard the current data. SetClipboardData takes ownership.
        std::vector<std::pair<UINT,HGLOBAL>> copies;
        for(const auto& format:formats_) {
            HGLOBAL copy=GlobalAlloc(GMEM_MOVEABLE,format.bytes.size());
            auto* bytes=copy?GlobalLock(copy):nullptr;
            if(!bytes){if(copy)GlobalFree(copy);for(const auto& item:copies)GlobalFree(item.second);return false;}
            std::memcpy(bytes,format.bytes.data(),format.bytes.size());GlobalUnlock(copy);copies.emplace_back(format.id,copy);
        }
        if(!EmptyClipboard()){for(const auto& item:copies)GlobalFree(item.second);return false;}
        bool ok=true;for(const auto& item:copies)if(!SetClipboardData(item.first,item.second)){GlobalFree(item.second);ok=false;}
        return ok;
    }
};
} // namespace rs::backend
