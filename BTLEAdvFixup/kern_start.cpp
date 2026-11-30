// SPDX-License-Identifier: GPL-3.0-only
// The HCI hook follows IntelBTPatcher (OpenIntelWireless/IntelBluetoothFirmware, GPLv3),
// the page hook follows BlueToolFixup (acidanthera/BrcmPatchRAM).
//
// Separate Lilu plugin: lets bluetoothd use extended LE advertising on a third-party
// controller. It only patches a process in memory, and does nothing without its boot
// flag. See docs/HOW-IT-WORKS.md. Nothing on disk changes.
#include <Headers/kern_api.hpp>
#include <Headers/kern_user.hpp>
#include <Headers/kern_util.hpp>
#include <Headers/plugin_start.hpp>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOUserClient.h>
#include <IOKit/usb/IOUSBHostDevice.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <mach/mach_time.h>
#include <sys/vnode.h>
#include <sys/vnode_if.h>
#include <sys/uio.h>
#include <sys/proc.h>
#include <sys/signal.h>
#include "BTLEAdvPatches.hpp"
#include "BTLEAdvHci.hpp"
#include "BTLEAdvAddressTrace.hpp"
#include "BTLEAdvCommandTrace.hpp"
#include "BTLEAdvWithdrawalProbe.hpp"
#include "BTLEAdvPresenceOrder.hpp"
#include "BTLEAdvOrder.hpp"
#include "BTLEAdvReportTrace.hpp"
#include "BTLEAdvLegacyRx.hpp"
#include "BTLEAdvServiceTrace.hpp"
#include "BTLEAdvServiceReadTrace.hpp"
#include "BTLEAdvStartupRead.hpp"
#include "BTLEAdvReceiverPrivate.hpp"
#include "BTLEAdvReceiverTracePayload.hpp"
#include "BTLEAdvReceiverIdentityPayload.hpp"
#include "BTLEAdvReceiverGuardPayload.hpp"
#include "BTLEAdvReceiverRefine.hpp"
#include "BTLEAdvVerify.hpp"
#include "BTLEAdvAdvLog.hpp"
#include "BTLEAdvKcSymbol.hpp"

// Patches bluetoothd's pages as they're validated, the same way BlueToolFixup does.
// Lilu's onProcLoad route was tried first and didn't apply to this process.
static mach_vm_address_t orig_cs_validate {};
// bluetoothd pages validated again while still patched, given their original bytes for the check (#62).
static uint32_t revalidations {};
static bool patchScanning {};
// Experimental, off by default: -btleadvnodupfilter turns bluetoothd's scan duplicate filter off.
static bool patchDuplicateFilter {};

// The original bytes of every bluetoothd page a kext patched, for APFS's integrity check (BTLEAdvVerify.hpp, #62).
// This hook sees BlueToolFixup's patches too when it runs outside BlueToolFixup's, that is when BTLEAdvFixup loads
// after BlueToolFixup. pagesLock, a mutex, guards patchedPages, pageScratch and the bluetoothd vnode; it's held
// across the validation of one bluetoothd page, never across an allocation, a registry write or the check itself.
static BTLEAdv::PatchedPages *patchedPages {};
static uint8_t *pageScratch {};
static IOLock *pagesLock {};
static vnode_t bluetoothdVnode {};
static uint32_t bluetoothdVid {};
static thread_call_t publishCall {};
static bool traceServicePages {};
// Separate opt-in experiment. Nothing is written unless the exact build, page
// order and both integrity-preservation hooks are ready.
static bool receiverRefineRequested {},receiverRefineActive {};
static bool apfsVerifyReady {};
static IOLock *receiverPagesLock {};
static BTLEAdv::PatchedPages *receiverPages {};
static uint8_t *receiverScratch {};
static vnode_t receiverVnode {};
static uint32_t receiverVid {};
static BTLEAdv::ReceiverRefine receiverRefine {};
static uint32_t receiverRevalidations {},receiverVerifyRescues {},receiverVerifyFailures {};
static void validateReceiverPage(vnode_t,memory_object_t,memory_object_offset_t,const void*,int*,int*,int*);
static void observeServicePage(vnode_t,memory_object_offset_t,const void*,int*,int*);

static void patched_cs_validate_page(vnode_t vp, memory_object_t pager, memory_object_offset_t page_offset,
                                     const void *data, int *validated_p, int *tainted_p, int *nx_p) {
    char path[PATH_MAX];
    int pathlen = PATH_MAX;
    if (vn_getpath(vp, path, &pathlen) != 0) {
        FunctionCast(patched_cs_validate_page, orig_cs_validate)(vp, pager, page_offset, data, validated_p, tainted_p, nx_p);
        return;
    }
    if ((traceServicePages || receiverRefineActive) && strcmp(path,BTLEAdv::kSharingdPath)==0) {
        if(receiverRefineActive)
            validateReceiverPage(vp,pager,page_offset,data,validated_p,tainted_p,nx_p);
        else {
            FunctionCast(patched_cs_validate_page, orig_cs_validate)(vp,pager,page_offset,data,validated_p,tainted_p,nx_p);
            observeServicePage(vp,page_offset,data,validated_p,tainted_p);
        }
        return;
    }
    if (LIKELY(strcmp(path,"/usr/sbin/bluetoothd")!=0)) {
        FunctionCast(patched_cs_validate_page, orig_cs_validate)(vp,pager,page_offset,data,validated_p,tainted_p,nx_p);
        return;
    }
    // The page as it came from disk, before any hook in the chain changes it.
    const bool keep = data && patchedPages && pageScratch && pagesLock;
    // A page validated again while it still holds its patches (#62, "Code Signature Invalid"): it gets its original
    // bytes back for the check, and its patches again after it.
    const BTLEAdv::PatchedPage *again = nullptr;
    if (keep) {
        IOLockLock(pagesLock);
        if (bluetoothdVnode == vp && bluetoothdVid == vnode_vid(vp))
            again = BTLEAdv::patchedPageAt(*patchedPages, page_offset, static_cast<const uint8_t *>(data));
        if (again) {
            memcpy(const_cast<void *>(data), again->original, PAGE_SIZE);
            __atomic_add_fetch(&revalidations, 1, __ATOMIC_RELAXED);
        }
        memcpy(pageScratch, data, PAGE_SIZE);
    }
    FunctionCast(patched_cs_validate_page, orig_cs_validate)(vp, pager, page_offset, data, validated_p, tainted_p, nx_p);
    // Each set only matches its own bluetoothd build; on any other build nothing changes.
    if (data)
        for (const auto &patch : BTLEAdv::kPatches)
            if ((!patch.scanningOnly || patchScanning) && (!patch.dupFilter || patchDuplicateFilter))
                KernelPatcher::findAndReplace(const_cast<void *>(data), PAGE_SIZE, patch.find, patch.size,
                                              patch.replace, patch.size);
    if (!keep)
        return;
    // Every recorded patch back, BlueToolFixup's included when its hook isn't in this chain. Only after a validation
    // that passed: a page that failed keeps the bytes it was checked with.
    if (again && validated_p && *validated_p && !(tainted_p && *tainted_p))
        memcpy(const_cast<void *>(data), again->patched, PAGE_SIZE);
    // A new vnode for the file has its own pages: the old records don't apply to it.
    const uint32_t vid = vnode_vid(vp);
    if (bluetoothdVnode != vp || bluetoothdVid != vid) {
        patchedPages->count = 0;
        bluetoothdVnode = vp;
        bluetoothdVid = vid;
    }
    const bool added = BTLEAdv::recordPatchedPage(*patchedPages, page_offset, pageScratch, static_cast<const uint8_t *>(data));
    IOLockUnlock(pagesLock);
    if (added && publishCall)
        thread_call_enter(publishCall);
}

// Startup-page delivery for the pinned receiver adapter. Own file epoch/cache;
// bluetoothd's patch records never participate in this process's validation.
static void validateReceiverPage(vnode_t vp,memory_object_t pager,memory_object_offset_t offset,
                                const void*data,int*validated,int*tainted,int*nx){
    if(!data){
        FunctionCast(patched_cs_validate_page,orig_cs_validate)(vp,pager,offset,data,validated,tainted,nx);
        return;
    }
    IOLockLock(receiverPagesLock);
    const uint32_t vid=vnode_vid(vp);
    if(receiverVnode!=vp||receiverVid!=vid){
        receiverPages->count=0;receiverPages->full=0;receiverRefine={};
        receiverVnode=vp;receiverVid=vid;
    }
    const auto *again=BTLEAdv::prepareReceiverValidation(*receiverPages,offset,
                        static_cast<uint8_t*>(const_cast<void*>(data)),receiverScratch);
    if(again)__atomic_add_fetch(&receiverRevalidations,1,__ATOMIC_RELAXED);
    FunctionCast(patched_cs_validate_page,orig_cs_validate)(vp,pager,offset,data,validated,tainted,nx);
    const bool valid=validated&&*validated&&!(tainted&&*tainted);
    if(traceServicePages)observeServicePage(vp,offset,data,validated,tainted);
    // Failed original validation stays failed with original bytes. No signing,
    // taint or execute-permission result from the validator is overridden.
    BTLEAdv::finishReceiverValidation(receiverRefine,*receiverPages,offset,
        static_cast<uint8_t*>(const_cast<void*>(data)),receiverScratch,again,valid,
        __atomic_load_n(&apfsVerifyReady,__ATOMIC_ACQUIRE));
    IOLockUnlock(receiverPagesLock);
    if(publishCall)thread_call_enter(publishCall);
}

// bluetoothd talks to the controller over USB control requests. Commands it doesn't send in
// the required order are added here, after the command they depend on. Their completion
// events reach bluetoothd as unmatched, as they already do for IntelBTPatcher's command.
static mach_vm_address_t orig_device_request {};
// deviceRequest runs on many threads at once. hciState is only read or changed with hciLock held,
// never across a USB call, and belongs to the one controller in hciOwner.
static BTLEAdv::State hciState {};
static IOLock *hciLock {};
static void *hciOwner {};
// Opt-in, read-only: observes bluetoothd's commands before this hook adds any commands.
// Addresses remain in kernel memory; only counts and a monotonic time are published.
static bool traceAddresses {};
static bool orderAsync {}; // -btleadvordered: dependent sends wait for USB completion.
static BTLEAdv::OrderState orderState {}; // under hciLock
static BTLEAdv::AddressTrace addressTrace {};   // under hciLock
static thread_call_t addressTraceCall {};
static void publishAddressTrace(thread_call_param_t, thread_call_param_t) {
    IOLockLock(hciLock);
    const BTLEAdv::AddressTrace s = addressTrace;
    IOLockUnlock(hciLock);
    char text[512];
    snprintf(text, sizeof(text),
             "v1 source=bluetoothd-command seq=%llu general=%llu set=%llu assignments=%llu "
             "changes=%llu repeats=%llu resets=%llu removals=%llu clears=%llu controllers=%llu lastChangeNs=%llu",
             s.sequence, s.generalWrites, s.setWrites, s.assignments, s.changes, s.repeats,
             s.resets, s.removals, s.clears, s.controllers, s.lastChangeNs);
    IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvAddressTrace", text);
}
// Opt-in complete incoming advertising reports. Raw identities stay in this
// bounded kernel table; only counters, temporary labels and times are published.
static bool traceReports {};
static bool legacyRx {}, legacyRxRequested {};
struct LegacyRxSummary {
    uint64_t reads, converted, passed, framingSkipped, metadataSkipped, ioFailures, restored, dropped, lastNs;
    unsigned lastResult, skippedResult, skippedProperties, skippedPower, skippedPrimary, skippedSecondary, skippedSID, skippedDataLength;
};
static LegacyRxSummary legacyRxSummary {}; // under reportLock
static IOSimpleLock *reportLock {};
static thread_call_t reportTraceCall {};
static BTLEAdv::ReportTrace reportTrace {};
static uint32_t reportWrapFailures {}, reportReadsPending {};
static constexpr uint32_t kReportReadsLimit=16;

// Opt-in metadata only. Keep all buffers, original completions and HCI events unchanged.
static bool traceCommandFlowRequested{},traceCommandFlow{};
static IOSimpleLock *commandFlowLock{};
static BTLEAdv::CommandTrace commandFlow{};
static uint32_t commandFlowPublishFailures{};
static uint64_t nowNanoseconds();
static bool withdrawalRequested{},withdrawalConfigured{},withdrawalControlReady{},withdrawalHookReady{};
static bool withdrawalRegistering{};
static BTLEAdv::WithdrawalProbe withdrawalProbe{}; // private data, under hciLock
static bool presenceOrderRequested{},presenceOrderEnabled{};
static BTLEAdv::PresenceOrderState presenceOrderState{}; // private; hciLock
static uint32_t presenceWritesPending{};
static void publishPresenceOrder(){
    if(!presenceOrderRequested||!hciLock)return;
    IOLockLock(hciLock);const auto v=presenceOrderState.stats;const auto epoch=presenceOrderState.epoch;
    const auto blocked=presenceOrderState.blocked;unsigned known=0,mapped=0,unresolved=0,groups=0;
    for(const auto&p:presenceOrderState.sets){known+=p.addressKnown&&p.parametersKnown&&p.randomLegacy;mapped+=p.key<BTLEAdv::kPresenceOrderKeys;unresolved+=p.pending;}
    for(const auto&g:presenceOrderState.groups)groups+=g.active;
    IOLockUnlock(hciLock);
    char text[1280];snprintf(text,sizeof(text),"v1 requested=%u enabled=%u epoch=%llu blocked=%u knownSets=%u mappedSets=%u unresolvedMetadata=%u unresolvedGroups=%u plans=%llu mapped=%llu rewrittenIntents=%llu unchangedIntents=%llu noAddress=%llu unsupported=%llu noOrder=%llu capacity=%llu stale=%llu metadataResets=%llu acknowledged=%llu failed=%llu ambiguous=%llu invalid=%llu modifiedUSBCompleted=%llu modifiedUSBFailed=%llu resourceFailed=%llu ackGroups=%llu ackGroupCommands=%llu ackGroupsRejected=%llu extraCommands=0",
        presenceOrderRequested?1U:0U,presenceOrderEnabled?1U:0U,epoch,unsigned(blocked),known,mapped,unresolved,groups,v.plans,v.mapped,v.rewritten,v.unchanged,v.noAddress,v.unsupported,v.noOrder,v.capacity,v.stale,v.resets,v.acknowledged,v.failed,v.ambiguous,v.invalid,v.USBCompleted,v.USBFailed,v.resourceFailed,v.groupsConfirmed,v.groupCommandsConfirmed,v.groupsRejected);
    IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvPresenceOrder",text);
}

static uint32_t withdrawalAllocationFailures{};
static void registerWithdrawalControl();
static void publishWithdrawalProbe(){
    if(!withdrawalRequested||!hciLock)return;
    // Registration runs on this deferred worker, after IOKit resources exist.
    if(withdrawalConfigured&&__atomic_load_n(&withdrawalHookReady,__ATOMIC_ACQUIRE))registerWithdrawalControl();
    IOLockLock(hciLock);BTLEAdv::withdrawalArmed(withdrawalProbe,nowNanoseconds());const auto s=withdrawalProbe.summary;IOLockUnlock(hciLock);
    char text[768];snprintf(text,sizeof(text),
        "v3 requested=%u configured=%u control=%u hook=%u armed=%u consumed=%u epoch=%llu observed=%llu eligible=%llu committed=%llu expired=%llu stale=%llu usbCompleted=%llu usbFailed=%llu lastFireNs=%llu armUntilNs=%llu lastStatus=%u lastBytes=%u lastLength=%u lastPadding=%u lastHandle=%u allocationFailures=%u extraCommands=0",
        withdrawalRequested?1U:0U,withdrawalConfigured?1U:0U,__atomic_load_n(&withdrawalControlReady,__ATOMIC_ACQUIRE)?1U:0U,__atomic_load_n(&withdrawalHookReady,__ATOMIC_ACQUIRE)?1U:0U,s.armed?1U:0U,s.consumed?1U:0U,s.epoch,s.observed,s.eligible,s.committed,s.expired,s.stale,s.usbCompleted,s.usbFailed,s.lastFireNs,s.armUntilNs,s.lastStatus,s.lastBytes,unsigned(s.lastLength),unsigned(s.lastPadding),unsigned(s.lastHandle),__atomic_load_n(&withdrawalAllocationFailures,__ATOMIC_RELAXED));
    IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvWithdrawalProbe",text);
    IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvWithdrawalCarrierMode",withdrawalProbe.carrierMode?"system-type09":"none");
    IOLockLock(hciLock);const auto window=withdrawalProbe.window;const bool windowEnabled=withdrawalProbe.windowEnabled;IOLockUnlock(hciLock);
    char windowText[256];snprintf(windowText,sizeof(windowText),"configured=%u active=%u remaining=%u maxCopies=8 maxWindowMs=20000 untilNs=%llu lastRepeatNs=%llu",windowEnabled?1U:0U,window.active?1U:0U,unsigned(window.remaining),window.untilNs,window.lastRepeatNs);
    IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvWithdrawalWindow",windowText);
    // Only AD types, lengths and lifecycle intent; no address, tag, hash or payload.
    for(unsigned handle=0;handle<32;++handle){
        IOLockLock(hciLock);const auto peer=withdrawalProbe.peers[handle];const auto now=nowNanoseconds();IOLockUnlock(hciLock);
        if(!peer.generation&&!peer.parameters&&!peer.profileKnown)continue;
        char types[65]{};for(unsigned i=0;i<peer.adTypeCount;++i)snprintf(types+2*i,3,"%02x",unsigned(peer.adTypes[i]));
        char key[64],profile[384];snprintf(key,sizeof(key),"BTLEAdvWithdrawalSet%u",handle);
        const auto age=peer.length&&now>=peer.firstNs?(now-peer.firstNs)/1000000ULL:0ULL;
        snprintf(profile,sizeof(profile),"v3 intentOnly=1 controllerAccepted=unknown handle=%u generation=%llu known=%u bytes=%u adTypes=%s typesTruncated=%u airDrop=%u parameters=%u legacyRandom=%u enabledIntent=%u everEnabledIntent=%u stableMs=%llu observedWrites=%u readinessReasons=%u",
            handle,peer.generation,peer.profileKnown?1U:0U,unsigned(peer.dataBytes),types,peer.typesTruncated?1U:0U,peer.hasAirDrop?1U:0U,peer.parameters?1U:0U,peer.legacyRandom?1U:0U,peer.enabled?1U:0U,peer.everEnabled?1U:0U,age,peer.hits,BTLEAdv::withdrawalReadiness(peer,now));
        IORegistryEntry::getRegistryRoot()->setProperty(key,profile);
    }

}
class BTLEAdvProbeControl final:public IOService {
    OSDeclareDefaultStructors(BTLEAdvProbeControl)
public:
    IOReturn setProperties(OSObject*properties) override {
        if(IOUserClient::clientHasPrivilege(current_task(),kIOClientPrivilegeAdministrator)!=kIOReturnSuccess)return kIOReturnNotPrivileged;
        auto*d=OSDynamicCast(OSDictionary,properties);
        auto*arm=d?OSDynamicCast(OSBoolean,d->getObject("ArmWithdrawalProbe")):nullptr;
        if(!d||d->getCount()!=1||!arm)return kIOReturnBadArgument;
        if(!withdrawalConfigured||!__atomic_load_n(&withdrawalHookReady,__ATOMIC_ACQUIRE)||!hciLock||!reportTraceCall)return kIOReturnNotReady;
        IOLockLock(hciLock);
        const bool ready=hciOwner!=nullptr;
        const bool accepted=ready&&(!arm->isTrue()||BTLEAdv::armWithdrawal(withdrawalProbe,nowNanoseconds()));
        if(ready&&!arm->isTrue())BTLEAdv::disarmWithdrawal(withdrawalProbe);
        IOLockUnlock(hciLock);
        thread_call_enter(reportTraceCall);return !ready?kIOReturnNotReady:accepted?kIOReturnSuccess:kIOReturnNotPermitted;
    }
};
OSDefineMetaClassAndStructors(BTLEAdvProbeControl,IOService)
static void registerWithdrawalControl(){
    bool expected=false;
    if(!withdrawalConfigured||__atomic_load_n(&withdrawalControlReady,__ATOMIC_ACQUIRE)||!__atomic_compare_exchange_n(&withdrawalRegistering,&expected,true,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return;
    auto*provider=IOService::getResourceService();auto*control=new BTLEAdvProbeControl;
    if(!provider||!control){if(control)control->release();__atomic_store_n(&withdrawalRegistering,false,__ATOMIC_RELEASE);return;}
    if(!control->init()){control->release();__atomic_store_n(&withdrawalRegistering,false,__ATOMIC_RELEASE);return;}
    if(!control->attach(provider)){control->release();__atomic_store_n(&withdrawalRegistering,false,__ATOMIC_RELEASE);return;}
    if(!control->start(provider)){control->detach(provider);control->release();__atomic_store_n(&withdrawalRegistering,false,__ATOMIC_RELEASE);return;}
    control->setName("BTLEAdvWithdrawalProbeControl");control->registerService();__atomic_store_n(&withdrawalControlReady,true,__ATOMIC_RELEASE);control->release();__atomic_store_n(&withdrawalRegistering,false,__ATOMIC_RELEASE);
}
static void publishCommandFlow(){
    if(!traceCommandFlow||!commandFlowLock)return;
    auto *snapshot=static_cast<BTLEAdv::CommandTraceSnapshot*>(IOMalloc(sizeof(BTLEAdv::CommandTraceSnapshot)));
    constexpr size_t capacity=14336;
    auto *text=static_cast<char*>(IOMalloc(capacity));
    if(!snapshot||!text){
        if(snapshot)IOFree(snapshot,sizeof(BTLEAdv::CommandTraceSnapshot));if(text)IOFree(text,capacity);
        __atomic_add_fetch(&commandFlowPublishFailures,1,__ATOMIC_RELAXED);return;
    }
    *snapshot={};IOSimpleLockLock(commandFlowLock);BTLEAdv::snapshotCommands(commandFlow,*snapshot);IOSimpleLockUnlock(commandFlowLock);
    const auto &a=snapshot->summary;
    int count=snprintf(text,capacity,"v1 epoch=%llu sequence=%llu commands=%llu complete=%llu status=%llu pending=%u invalid=%llu unmatched=%llu ambiguous=%llu overflow=%llu stale=%llu creditsKnown=%u credits=%u uncertain=%u lastAckNs=%llu publishFailures=%u writes=0",
        a.epoch,a.sequence,a.commands,a.completions,a.statuses,a.pending,a.invalid,a.unmatched,a.ambiguous,a.overflow,a.stale,
        a.creditsKnown?1U:0U,unsigned(a.credits),a.uncertain?1U:0U,a.lastAckNs,__atomic_load_n(&commandFlowPublishFailures,__ATOMIC_RELAXED));
    auto *root=IORegistryEntry::getRegistryRoot();if(count>0&&size_t(count)<capacity)root->setProperty("BTLEAdvCommandFlow",text);
    size_t used=0;bool complete=true;
    for(size_t i=0;i<snapshot->count;++i){const auto &r=snapshot->records[i];
        count=snprintf(text+used,capacity-used,"seq=%llu command=%llu atNs=%llu opcode=%u kind=%u origin=%u handle=%u status=%u credits=%u aux=%u adShape=%u\n",
            r.sequence,r.command,r.atNs,unsigned(r.opcode),unsigned(r.kind),unsigned(r.origin),unsigned(r.handle),unsigned(r.status),unsigned(r.credits),unsigned(r.aux),unsigned(r.adShape));
        if(count<0||size_t(count)>=capacity-used){complete=false;break;}used+=size_t(count);
    }
    if(complete){if(!snapshot->count)text[0]=0;root->setProperty("BTLEAdvCommandFlowRecords",text);}
    else __atomic_add_fetch(&commandFlowPublishFailures,1,__ATOMIC_RELAXED);
    IOFree(text,capacity);IOFree(snapshot,sizeof(BTLEAdv::CommandTraceSnapshot));
}
static void observeCommandSubmission(void *device,const uint8_t*bytes,size_t captured,size_t transport,BTLEAdv::CommandOrigin origin){
    if(!traceCommandFlow||!commandFlowLock||!reportLock||!hciLock)return;
    IOLockLock(hciLock);
    if(hciOwner!=device){IOLockUnlock(hciLock);return;}
    if(withdrawalConfigured&&origin==BTLEAdv::CommandOrigin::Driver)BTLEAdv::noteWithdrawalIntent(withdrawalProbe,bytes,captured,transport,nowNanoseconds());
    if(presenceOrderEnabled)BTLEAdv::notePresenceOrderCommand(presenceOrderState,bytes,captured,transport,nowNanoseconds());
    IOSimpleLockLock(reportLock);const auto epoch=reportTrace.summary.epochs;IOSimpleLockUnlock(reportLock);
    IOSimpleLockLock(commandFlowLock);BTLEAdv::noteCommandSent(commandFlow,bytes,captured,transport,origin,epoch,nowNanoseconds());IOSimpleLockUnlock(commandFlowLock);
    IOLockUnlock(hciLock);thread_call_enter(reportTraceCall);
}
static bool observeCommandEvents(const uint8_t*bytes,size_t length,uint64_t epoch,uint64_t now){
    if(!traceCommandFlow||!commandFlowLock)return false;
    if(presenceOrderEnabled&&hciLock&&reportLock){
        IOLockLock(hciLock);IOSimpleLockLock(reportLock);const bool current=epoch==reportTrace.summary.epochs;IOSimpleLockUnlock(reportLock);
        if(current)BTLEAdv::notePresenceOrderEvents(presenceOrderState,bytes,length,now);
        IOLockUnlock(hciLock);
    }
    IOSimpleLockLock(commandFlowLock);
    const auto before=commandFlow.summary;
    BTLEAdv::noteCommandEvents(commandFlow,bytes,length,epoch,now);
    const bool changed=before.sequence!=commandFlow.summary.sequence||before.invalid!=commandFlow.summary.invalid||before.epoch!=commandFlow.summary.epoch;
    IOSimpleLockUnlock(commandFlowLock);return changed;
}

static void publishReportTrace(thread_call_param_t, thread_call_param_t) {
    IOSimpleLockLock(reportLock);
    const auto s=reportTrace.summary;
    const auto legacy=legacyRxSummary;
    IOSimpleLockUnlock(reportLock);
    char text[1536];
    snprintf(text,sizeof(text),
        "v1 seq=%llu reads=%llu readFail=%llu oversize=%llu epochs=%llu staleReads=%llu "
        "events=%llu legacy=%llu extended=%llu fragments=%llu truncated=%llu malformed=%llu airdrop=%llu "
        "identities=%llu evicted=%llu keyChanges=%llu tagChanges=%llu sidChanges=%llu typeChanges=%llu "
        "sameKeyRecentNew=%llu oldReportsAfterNew=%llu pairNs=%llu priorSeenAgeNs=%llu "
        "oldLabel=%llu newLabel=%llu oldType=%u newType=%u oldSID=%u newSID=%u sameTag=%u oldReportNs=%llu",
        s.sequence,s.reads,s.readFailures,s.oversize,s.epochs,s.staleReads,
        s.events,s.legacy,s.extended,s.fragments,s.truncated,s.malformed,s.airdrop,
        s.assignments,s.evictions,s.keyChanges,s.tagChanges,s.sidChanges,s.typeChanges,
        s.sameKeyRecentNew,s.oldReportsAfterNew,s.lastPairNs,s.previousLastSeenAgeNs,
        s.oldLabel,s.newLabel,s.oldType,s.newType,s.oldSID,s.newSID,s.sameTag,s.lastOldReportNs);
    IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvReportTrace",text);
    publishCommandFlow();
    publishWithdrawalProbe();
    publishPresenceOrder();
    if (legacyRx) {
        snprintf(text,sizeof(text),
            "v1 reads=%llu converted=%llu passed=%llu framingSkipped=%llu metadataSkipped=%llu "
            "ioFailures=%llu restored=%llu dropped=%llu lastNs=%llu lastResult=%u "
            "skippedResult=%u skippedProperties=%u skippedPower=%u skippedPrimary=%u skippedSecondary=%u skippedSID=%u skippedDataLength=%u",
            legacy.reads,legacy.converted,legacy.passed,legacy.framingSkipped,legacy.metadataSkipped,
            legacy.ioFailures,legacy.restored,legacy.dropped,legacy.lastNs,legacy.lastResult,
            legacy.skippedResult,legacy.skippedProperties,legacy.skippedPower,legacy.skippedPrimary,
            legacy.skippedSecondary,legacy.skippedSID,legacy.skippedDataLength);
        IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvLegacyRxTrace",text);
    }
}
static void resetReportTrace() {
    if (!traceReports) return;
    IOSimpleLockLock(reportLock);
    BTLEAdv::resetReportIdentities(reportTrace);
    IOSimpleLockUnlock(reportLock);
    thread_call_enter(reportTraceCall);
}
// An added command never waits longer than this, even when the caller's request had no timeout.
static constexpr uint32_t kExtraTimeoutMS = 1000;

// The LE Data Length Change fix (OpenIntelWireless#514) needs the controller's interrupt IN pipe,
// which is only reachable through IOUSBHostPipe: the pipe is remembered when it's created.
static mach_vm_address_t orig_pipe_io {};
static mach_vm_address_t orig_init_pipe {};
static mach_vm_address_t orig_init_pipe_config {};
static void *interruptPipe {};
// Written when a command goes out (any thread) and read when an interrupt read is submitted or completes
// (the USB workloop). lengthLock is a spinlock held only around the table itself: never across a USB
// call, an allocation or a registry write. Taken after hciLock when both are needed, never before.
// Entries are per connection handle and expire after 2 s (audit BT03; this also bounds BT02's window).
static BTLEAdv::DataLengthState lengthState {};
static IOSimpleLock *lengthLock {};
static uint32_t lengthRewrites {}, lengthFailures {}, lengthExpiredSeen {}, lengthAbortsSeen {};
static uint32_t bumpCounter(uint32_t &counter) { return __atomic_add_fetch(&counter, 1, __ATOMIC_RELAXED); }
static uint64_t nowNanoseconds() {
    uint64_t now = 0;
    absolutetime_to_nanoseconds(mach_absolute_time(), &now);
    return now;
}

// Observes the existing signature-validation route without registering UserPatcher
// process callbacks (those can implicitly modify the process load environment).
static BTLEAdv::ServicePageTrace servicePageTrace {};
static IOSimpleLock *servicePageLock {};
static thread_call_t servicePagePublishCall {};
static vnode_t servicePageVnode {};
static uint32_t servicePageVid {};
static BTLEAdv::ServiceReadTrace serviceReadTrace {};
static mach_vm_address_t orig_apfs_read {};
static uint32_t serviceReadHookReady {};
static bool traceStartupRead {};
static uint32_t startupReadHookReady {};
static uint32_t servicePageHookReady {};
static mach_vm_address_t orig_startup_qos {};
static void *(*startupGetBSD)(task_t) {};
static vm_map_t (*startupGetMap)(task_t) {};
static vm_map_offset_t (*startupMapMin)(vm_map_t) {};
static kern_return_t (*startupReadMap)(vm_map_t,vm_map_address_t,const void*,vm_size_t) {};
static uint64_t startupReadTargets {},startupReadReady {},startupReadFailures {},startupReadLastNs {};
static uint32_t startupReadLastResult {};
static bool receiverPrivateRequested {};
static bool receiverPrivateTrace {};
static bool receiverIdentityKey {};
static bool receiverGuardTraceRequested {};
struct ReceiverGuardCounters {
    uint64_t attempts{},installed{},already{},refused{},rolledBack{},fatal{};
    uint32_t lastResult{},lastPID{};
};
static ReceiverGuardCounters receiverGuardCounters {};
static uint32_t receiverPrivateHalted {};
static kern_return_t (*privateWriteMap)(vm_map_t,const void*,vm_map_address_t,vm_size_t) {};
static kern_return_t (*privateProtectMap)(vm_map_t,mach_vm_address_t,mach_vm_size_t,boolean_t,vm_prot_t) {};
static boolean_t (*privateCheckMap)(vm_map_t,vm_map_offset_t,vm_map_offset_t,vm_prot_t) {};
static uint64_t privateAttempts {},privateInstalled {},privateAlready {},privateRefused {},privateRolledBack {},privateFatal {};
static uint32_t privateLastResult {};
static uint32_t privateLastPID {};
static void refreshReceiverTailActive(){
    receiverRefineActive=receiverRefineRequested&&receiverPagesLock&&receiverPages&&receiverScratch&&
        __atomic_load_n(&servicePageHookReady,__ATOMIC_ACQUIRE)&&
        __atomic_load_n(&startupReadHookReady,__ATOMIC_ACQUIRE)&&
        __atomic_load_n(&apfsVerifyReady,__ATOMIC_ACQUIRE);
}
// A standalone startup observation, not a UserPatcher process registration.
// Original QoS first. The private branch uses native per-map COW and restores RX;
// no process/signing flags, environment or vnode data are modified.
static void patched_startup_qos(task_t task,thread_t thread){
    FunctionCast(patched_startup_qos,orig_startup_qos)(task,thread);
    if(!traceStartupRead||(receiverRefineRequested&&!receiverRefineActive)||!task||
       __atomic_load_n(&receiverPrivateHalted,__ATOMIC_ACQUIRE))return;
    auto *process=static_cast<proc_t>(startupGetBSD(task));
    if(!process)return;
    char name[32]{};proc_name(proc_pid(process),name,sizeof(name));
    if(strcmp(name,"sharingd"))return;
    auto map=startupGetMap(task);if(!map)return;
    const auto result=BTLEAdv::readReceiverStartup(uint64_t(startupMapMin(map)),
        [map](uint64_t address,void *buffer,size_t length){
            return startupReadMap(map,vm_map_address_t(address),buffer,vm_size_t(length));
        },receiverRefineActive?BTLEAdv::kReceiverTailPayload:nullptr,
          receiverRefineActive?sizeof(BTLEAdv::kReceiverTailPayload):0);
    bool privateTried=false;auto privateResult=BTLEAdv::PrivateResult::Rejected;
    bool guardTried=false;auto guardResult=BTLEAdv::PrivateResult::Rejected;
    if(receiverPrivateRequested&&(result==BTLEAdv::StartupReadResult::Ready||result==BTLEAdv::StartupReadResult::TailNotZero)){
        privateTried=true;
        auto *scratch=static_cast<BTLEAdv::PrivateScratch*>(IOMalloc(sizeof(BTLEAdv::PrivateScratch)));
        if(scratch){
            privateResult=BTLEAdv::installReceiverPrivate(uint64_t(startupMapMin(map)),*scratch,
                [map](uint64_t at,void*p,size_t n){return startupReadMap(map,at,p,n);},
                [map](uint64_t at,const void*p,size_t n){return privateWriteMap(map,p,at,n);},
                [map](uint64_t at,unsigned flags){return privateProtectMap(map,at,4096,FALSE,vm_prot_t(flags));},
                [map](uint64_t at){return privateCheckMap(map,at,at+4096,VM_PROT_READ|VM_PROT_EXECUTE)&&
                    !privateCheckMap(map,at,at+4096,VM_PROT_WRITE);},
                receiverIdentityKey?BTLEAdv::kReceiverIdentityPayload:receiverPrivateTrace?BTLEAdv::kReceiverTracePayload:BTLEAdv::kReceiverTailPayload,
                receiverIdentityKey?sizeof(BTLEAdv::kReceiverIdentityPayload):receiverPrivateTrace?sizeof(BTLEAdv::kReceiverTracePayload):sizeof(BTLEAdv::kReceiverTailPayload));
            if(receiverGuardTraceRequested&&(privateResult==BTLEAdv::PrivateResult::Installed||
                    privateResult==BTLEAdv::PrivateResult::AlreadyInstalled)) {
                guardTried=true;
                guardResult=BTLEAdv::installReceiverGuardTrace(uint64_t(startupMapMin(map)),*scratch,
                    BTLEAdv::kReceiverGuardPayload,sizeof(BTLEAdv::kReceiverGuardPayload),
                    BTLEAdv::kReceiverGuardSites,5,
                    [map](uint64_t at,void*p,size_t n){return startupReadMap(map,at,p,n);},
                    [map](uint64_t at,const void*p,size_t n){return privateWriteMap(map,p,at,n);},
                    [map](uint64_t at,unsigned flags){return privateProtectMap(map,at,4096,FALSE,vm_prot_t(flags));},
                    [map](uint64_t at){return privateCheckMap(map,at,at+4096,VM_PROT_READ|VM_PROT_EXECUTE)&&
                        !privateCheckMap(map,at,at+4096,VM_PROT_WRITE);});
            }
            IOFree(scratch,sizeof(BTLEAdv::PrivateScratch));
        }
    }
    const auto stamp=nowNanoseconds();
    IOSimpleLockLock(servicePageLock);
    const bool startupReady=result==BTLEAdv::StartupReadResult::Ready||
        (privateTried&&privateResult==BTLEAdv::PrivateResult::AlreadyInstalled);
    ++startupReadTargets;startupReadLastResult=uint32_t(startupReady?BTLEAdv::StartupReadResult::Ready:result);startupReadLastNs=stamp;
    if(startupReady)++startupReadReady;else ++startupReadFailures;
    if(privateTried){
        ++privateAttempts;privateLastResult=uint32_t(privateResult);privateLastPID=uint32_t(proc_pid(process));
        if(privateResult==BTLEAdv::PrivateResult::Installed)++privateInstalled;
        else if(privateResult==BTLEAdv::PrivateResult::AlreadyInstalled)++privateAlready;
        else if(privateResult==BTLEAdv::PrivateResult::RolledBack)++privateRolledBack;
        else if(privateResult==BTLEAdv::PrivateResult::Fatal)++privateFatal;
        else ++privateRefused;
    }
    if(guardTried){
        ++receiverGuardCounters.attempts;receiverGuardCounters.lastResult=uint32_t(guardResult);
        receiverGuardCounters.lastPID=uint32_t(proc_pid(process));
        if(guardResult==BTLEAdv::PrivateResult::Installed)++receiverGuardCounters.installed;
        else if(guardResult==BTLEAdv::PrivateResult::AlreadyInstalled)++receiverGuardCounters.already;
        else if(guardResult==BTLEAdv::PrivateResult::RolledBack)++receiverGuardCounters.rolledBack;
        else if(guardResult==BTLEAdv::PrivateResult::Fatal)++receiverGuardCounters.fatal;
        else ++receiverGuardCounters.refused;
    }
    IOSimpleLockUnlock(servicePageLock);
    const bool privateFailed=(privateTried&&privateResult==BTLEAdv::PrivateResult::Fatal)||
        (guardTried&&guardResult==BTLEAdv::PrivateResult::Fatal);
    if(privateFailed)__atomic_store_n(&receiverPrivateHalted,1U,__ATOMIC_RELEASE);
    thread_call_enter(servicePagePublishCall);
    if(privateFailed){
        // Native rollback failed: stop this target before user execution and
        // disable further attempts this boot. Never change enforcement flags.
        proc_signal(proc_pid(process),SIGKILL);
    }
}
// Metadata-only pass-through. No buffer pointer is read or written, no UIO
// operation is advanced here, and the original result is always returned.
static int patched_apfs_read(struct vnop_read_args *args) {
    if(!traceServicePages||!servicePageLock||!args||!args->a_vp||!args->a_uio)
        return FunctionCast(patched_apfs_read,orig_apfs_read)(args);
    const uint32_t vid=vnode_vid(args->a_vp);
    IOSimpleLockLock(servicePageLock);
    const bool target=args->a_vp==servicePageVnode&&vid==servicePageVid&&servicePageTrace.uuid;
    const uint64_t epoch=servicePageTrace.epochs;
    IOSimpleLockUnlock(servicePageLock);
    if(!target)return FunctionCast(patched_apfs_read,orig_apfs_read)(args);
    const int64_t offset=uio_offset(args->a_uio),before=uio_resid(args->a_uio);
    const bool kernel=!uio_isuserspace(args->a_uio),reading=uio_rw(args->a_uio)==UIO_READ;
    const int vectors=uio_iovcnt(args->a_uio);const uint32_t flags=uint32_t(args->a_ioflag);
    const int error=FunctionCast(patched_apfs_read,orig_apfs_read)(args);
    const int64_t after=uio_resid(args->a_uio);const uint32_t afterVid=vnode_vid(args->a_vp);
    const uint64_t stamp=nowNanoseconds();
    IOSimpleLockLock(servicePageLock);
    const bool same=args->a_vp==servicePageVnode&&vid==servicePageVid&&afterVid==vid&&
        epoch==servicePageTrace.epochs&&servicePageTrace.uuid;
    if(same)BTLEAdv::recordServiceRead(serviceReadTrace,offset,before,after,kernel,reading,vectors,flags,error,stamp);
    IOSimpleLockUnlock(servicePageLock);
    if(same)thread_call_enter(servicePagePublishCall);
    return error;
}
static void publishServicePageTrace(thread_call_param_t,thread_call_param_t){
    IOSimpleLockLock(servicePageLock);
    const auto s=servicePageTrace;const auto reads=serviceReadTrace;
    const auto guard=receiverGuardCounters;
    const auto targets=startupReadTargets,ready=startupReadReady,failures=startupReadFailures,lastStartup=startupReadLastNs;
    const auto startupResult=startupReadLastResult;
    const auto attempts=privateAttempts,installed=privateInstalled,already=privateAlready;
    const auto refused=privateRefused,rolledBack=privateRolledBack,fatal=privateFatal;
    const auto privateResult=privateLastResult,lastPID=privateLastPID;
    IOSimpleLockUnlock(servicePageLock);
    char text[576];
    snprintf(text,sizeof(text),
        "v1 epochs=%llu pages=%llu validated=%llu unverified=%llu lastNs=%llu "
        "uuid=%u caveZero=%u keyEntry=%u outer=%u approved=%u offsetModes=%u "
        "uuidFirstNs=%llu caveFirstNs=%llu keyFirstNs=%llu outerFirstNs=%llu approvedFirstNs=%llu tailZero=%u tailFirstNs=%llu writes=0",
        s.epochs,s.pages,s.validated,s.unverified,s.lastNs,s.uuid?1U:0U,s.caveZero?1U:0U,
        s.keyEntry?1U:0U,s.outer?1U:0U,s.approved?1U:0U,s.offsetModes,
        s.uuidFirstNs,s.caveFirstNs,s.keyFirstNs,s.outerFirstNs,s.approvedFirstNs,s.tailZero?1U:0U,s.tailFirstNs);
    auto *root=IORegistryEntry::getRegistryRoot();
    root->setProperty("BTLEAdvServicePageTrace",text);
    root->setProperty("BTLEAdvServicePageTraceEnabled",traceServicePages);
    snprintf(text,sizeof(text),"v1 hook=%u calls=%llu kernel=%llu user=%llu errors=%llu invalid=%llu "
        "headerOverlap=%llu kernelPayloadCovered=%llu userPayloadCovered=%llu requested=%llu completed=%llu "
        "lastOffset=%llu lastRequested=%llu lastCompleted=%llu lastFlags=%u flagsSeen=%u lastVectors=%u lastNs=%llu writes=0",
        __atomic_load_n(&serviceReadHookReady,__ATOMIC_ACQUIRE),reads.calls,reads.kernelReads,reads.userReads,reads.errors,reads.invalid,
        reads.headerOverlap,reads.kernelPayloadCovered,reads.userPayloadCovered,reads.requestedBytes,reads.completedBytes,
        reads.lastOffset,reads.lastRequested,reads.lastCompleted,reads.lastFlags,reads.flagsSeen,reads.lastVectors,reads.lastNs);
    root->setProperty("BTLEAdvServiceReadTrace",text);
    snprintf(text,sizeof(text),"v1 hook=%u targets=%llu ready=%llu failures=%llu lastResult=%u lastNs=%llu readWrites=0",
        __atomic_load_n(&startupReadHookReady,__ATOMIC_ACQUIRE),targets,ready,failures,startupResult,lastStartup);
    root->setProperty("BTLEAdvServiceStartupReadTrace",text);
    snprintf(text,sizeof(text),"v1 requested=%u trace=%u hook=%u attempts=%llu installed=%llu already=%llu refused=%llu rolledBack=%llu fatal=%llu lastResult=%u lastPID=%u halted=%u sharedWrites=0",
        receiverPrivateRequested?1U:0U,receiverPrivateTrace?1U:0U,__atomic_load_n(&startupReadHookReady,__ATOMIC_ACQUIRE),
        attempts,installed,already,refused,rolledBack,fatal,privateResult,lastPID,
        __atomic_load_n(&receiverPrivateHalted,__ATOMIC_ACQUIRE));
    root->setProperty("BTLEAdvReceiverPrivate",text);
    root->setProperty("BTLEAdvReceiverPresenceKey",receiverPrivateRequested?(receiverIdentityKey?"uuid16":"uuid16-hash8"):"original");
    snprintf(text,sizeof(text),"v1 requested=%u attempts=%llu installed=%llu already=%llu refused=%llu rolledBack=%llu fatal=%llu lastResult=%u lastPID=%u halted=%u decisionOverrides=0 sharedWrites=0",
        receiverGuardTraceRequested?1U:0U,guard.attempts,guard.installed,guard.already,guard.refused,
        guard.rolledBack,guard.fatal,guard.lastResult,guard.lastPID,
        __atomic_load_n(&receiverPrivateHalted,__ATOMIC_ACQUIRE));
    root->setProperty("BTLEAdvReceiverGuardTrace",text);
}
static void observeServicePage(vnode_t vp,memory_object_offset_t offset,const void*data,int*validated,int*tainted){
    const uint32_t vid=vnode_vid(vp);
    const uint64_t stamp=nowNanoseconds();
    const bool valid=validated&&*validated&&!(tainted&&*tainted);
    IOSimpleLockLock(servicePageLock);
    if(servicePageVnode!=vp||servicePageVid!=vid){
        servicePageVnode=vp;servicePageVid=vid;BTLEAdv::newServiceFileEpoch(servicePageTrace);serviceReadTrace={};
    }
    BTLEAdv::recordServicePage(servicePageTrace,static_cast<const uint8_t*>(data),PAGE_SIZE,offset,valid,stamp);
    IOSimpleLockUnlock(servicePageLock);
    thread_call_enter(servicePagePublishCall);
}
static void registerServicePageObservation(){
    if(!checkKernelArgument("-btleadvservicetrace"))return;
    servicePageLock=IOSimpleLockAlloc();
    if(servicePageLock)servicePagePublishCall=thread_call_allocate(publishServicePageTrace,nullptr);
    if(!servicePageLock||!servicePagePublishCall){
        if(servicePageLock){IOSimpleLockFree(servicePageLock);servicePageLock=nullptr;}
        SYSLOG("btleadv","no memory for service page observation; it stays off");return;
    }
    traceServicePages=true;
    thread_call_enter(servicePagePublishCall);
}
static void observeReportCompletion(IOMemoryDescriptor *buffer, IOReturn status, uint32_t bytes, uint64_t epoch) {
    uint8_t event[512] {};
    const uint64_t now=nowNanoseconds();
    bool failed=status!=kIOReturnSuccess || !buffer || bytes>(buffer?buffer->getLength():0);
    const bool oversize=bytes>sizeof(event);
    if (!failed && !oversize && bytes) {
        const bool held=buffer->prepare(kIODirectionInOut)==kIOReturnSuccess;
        if (held) {
            failed=buffer->readBytes(0,event,bytes)!=bytes;
            buffer->complete(kIODirectionInOut);
        } else failed=true;
    }
    IOSimpleLockLock(reportLock);
    bool changed;
    const bool currentFlowEpoch=epoch==reportTrace.summary.epochs;
    if (epoch!=reportTrace.summary.epochs) {
        ++reportTrace.summary.reads;++reportTrace.summary.sequence;++reportTrace.summary.staleReads;
        changed=true;
    } else if (failed || oversize) {
        ++reportTrace.summary.reads;++reportTrace.summary.sequence;
        if (failed) ++reportTrace.summary.readFailures;
        if (oversize) ++reportTrace.summary.oversize;
        changed=true;
    } else changed=BTLEAdv::traceReportRead(reportTrace,event,bytes,now);
    IOSimpleLockUnlock(reportLock);
    if(currentFlowEpoch&&!failed&&!oversize)changed=observeCommandEvents(event,bytes,epoch,now)||changed;
    if (changed) thread_call_enter(reportTraceCall);
}
static void noteLegacyRx(BTLEAdv::LegacyRxResult result, bool failed, bool restored, bool dropped,
                          const uint8_t *packet=nullptr, size_t size=0) {
    const uint64_t now=nowNanoseconds();
    IOSimpleLockLock(reportLock);
    auto &s=legacyRxSummary;++s.reads;s.lastNs=now;s.lastResult=unsigned(result);
    if (failed) ++s.ioFailures;
    else if (result==BTLEAdv::LegacyRxResult::Converted) ++s.converted;
    else if (result==BTLEAdv::LegacyRxResult::Framing) ++s.framingSkipped;
    else if (result==BTLEAdv::LegacyRxResult::Metadata) ++s.metadataSkipped;
    else ++s.passed;
    if (restored) ++s.restored;
    if (dropped) ++s.dropped;
    if (result!=BTLEAdv::LegacyRxResult::Converted && packet && size>=28 && packet[0]==0x3e && packet[2]==0x0d) {
        s.skippedResult=unsigned(result);s.skippedProperties=unsigned(packet[4]|unsigned(packet[5])<<8);
        s.skippedPrimary=packet[13];s.skippedSecondary=packet[14];s.skippedSID=packet[15];
        s.skippedPower=packet[16];s.skippedDataLength=packet[27];
    }
    const bool publish=s.reads==1 || (result==BTLEAdv::LegacyRxResult::Converted && s.converted==1) || s.reads%64==0 || failed;
    IOSimpleLockUnlock(reportLock);
    if (publish) thread_call_enter(reportTraceCall);
}
// Experimental representation compatibility, after the read-only raw observation.
// No wait, identity lookup, advertiser merging or alteration of AD/RSSI bytes.
static void normalizeLegacyCompletion(IOMemoryDescriptor *buffer, IOReturn &status, uint32_t &bytes) {
    if (status!=kIOReturnSuccess || !buffer || bytes<4 || bytes>257 || bytes>buffer->getLength()) {
        noteLegacyRx(BTLEAdv::LegacyRxResult::NotTarget,false,false,false);return;
    }
    if (buffer->prepare(kIODirectionInOut)!=kIOReturnSuccess) {
        noteLegacyRx(BTLEAdv::LegacyRxResult::Buffer,true,false,false);return;
    }
    uint8_t original[257]{},output[257]{};
    if (buffer->readBytes(0,original,bytes)!=bytes) {
        buffer->complete(kIODirectionInOut);
        noteLegacyRx(BTLEAdv::LegacyRxResult::Buffer,true,false,false);return;
    }
    size_t used=0;
    const auto result=BTLEAdv::convertLegacyReport(original,bytes,output,sizeof(output),used);
    bool failed=false,restored=false,dropped=false;
    auto recorded=result;
    if (result==BTLEAdv::LegacyRxResult::Converted) {
        if (buffer->writeBytes(0,output,used)==used) bytes=uint32_t(used);
        else {
            // A partial write may have changed the prefix. Restore it completely
            // before forwarding the original length. If even restoration fails,
            // report failed I/O rather than delivering a malformed HCI packet.
            failed=true;recorded=BTLEAdv::LegacyRxResult::Buffer;
            restored=buffer->writeBytes(0,original,bytes)==bytes;
            if (!restored) {status=kIOReturnError;bytes=0;dropped=true;}
        }
    }
    buffer->complete(kIODirectionInOut);
    noteLegacyRx(recorded,failed,restored,dropped,original,result==BTLEAdv::LegacyRxResult::Converted?0:bytes);
}
// Asynchronous originals the added commands were sent beside (audit P-R06), so testers' reports show
// whether that case happens before anything is changed for it.
static uint32_t asyncSeen {};
// Interrupt IN pipes of the Intel controller seen being created.
static uint32_t eventPipes {};

static IOReturn patched_device_request(void *that, IOService *provider, StandardUSB::DeviceRequest &request, void *data,
                                       IOMemoryDescriptor *descriptor, unsigned int &length,
                                       IOUSBHostCompletion *completion, uint32_t timeout);

// Evidence for tests, in the I/O Registry root. Set only on rare events, in thread context.
static uint32_t extraCommands {}, setAddresses {}, extraFailures {}, enableAddresses {};
static BTLEAdv::PrivacyStats privacyStats {};   // under hciLock
static bool privacyChanged {};
// -btleadvlog, or itlawdlsched with bit 2 (ForbiddenItlwm's diagnostics): advertising parameters and enables as
// bluetoothd sends them (BTLEAdvAdvLog.hpp; BTLEAdvAdvSets, BTLEAdvAdvLog). Read-only; under hciLock.
static bool advLogOn {};
static BTLEAdv::AdvLog advLog {};
static void publishAdvLog();
static void noteHook(const char *key, uint32_t value) {
    IORegistryEntry::getRegistryRoot()->setProperty(key, value, 32);
}

// APFS's check of file data read from disk (#62). For bluetoothd's file, when the block being checked holds a
// page as the patches left it, the check gets a copy with that page's original bytes; the pages themselves keep
// their patches. Every other file, and every other kind of call, goes straight through.
// decmpfs calls the filesystem's function through the vnode's operation table (the kernel inlines VNOP_VERIFY
// there), so the hook is on APFS's apfs_vnop_verify, which takes the arguments as one struct.
struct VerifyArgs {
    void *desc;
    vnode_t vp;
    off_t foffset;
    uint8_t *buf;
    size_t bufsize;
    size_t *verifyBlockSize;
    void **verifyContext;
    int flags;
    vfs_context_t context;
#if !defined(BTLEADV_SEQUOIA) && !defined(BTLEADV_SONOMA)
    void *verifyKind;   // from macOS 26
#endif
};
static mach_vm_address_t orig_apfs_verify {};
static uint32_t verifyRescues {}, verifyRescueFailures {};

// #121: _apfs_vnop_verify's address, found in the Boot KC's symbol table when Lilu's patcher loads
// (BTLEAdvKcSymbol.hpp). Without keepsyms=1 the kernel frees that table about a second into boot, at about the time
// APFS loads, so a lookup by name on APFS's load event can read freed memory (Lilu faulted at boot on one Mac).
// Found early, the hook is routed by address and needs no lookup then. BTLEAdvVerifyLookup is the early lookup's
// result (1 found, other values as BTLEAdv::KcLookup). With keepsyms=1, BTLEAdvVerifyLookupMatch is 1 when Lilu's
// own lookup on APFS's load gives the same address.
static bool apfsHookWanted {}, keepSymbols {};
static mach_vm_address_t apfsVerifyAddress {};
static const uint8_t *readRunningKC(void *, uint64_t addr, uint64_t) {
    return reinterpret_cast<const uint8_t *>(addr);
}
static void findApfsVerify() {
    uint32_t result = BTLEAdv::KcNoHeader;
    MachInfo *kc = MachInfo::create();
    if (kc) {
        const mach_vm_address_t base = kc->findKernelBase();
        MachInfo::deleter(kc);
        uint64_t value = 0;
        if (base)
            result = BTLEAdv::kcFindSymbol(nullptr, readRunningKC, base, "com.apple.filesystems.apfs",
                                           "_apfs_vnop_verify", value);
        if (result == BTLEAdv::KcFound)
            apfsVerifyAddress = value;
    }
    if (result != BTLEAdv::KcFound)
        SYSLOG("btleadv", "integrity check: _apfs_vnop_verify not found in the Boot KC (%u)", result);
    noteHook("BTLEAdvVerifyLookup", result);
}

static int patched_apfs_verify(VerifyArgs *args) {
    if(!args||!args->buf||!args->bufsize||args->foffset<0||(args->flags&~2))
        return FunctionCast(patched_apfs_verify,orig_apfs_verify)(args);
    IOLock *lock=nullptr;BTLEAdv::PatchedPages *records=nullptr;
    bool receiver=false;
    if(args->vp==bluetoothdVnode&&pagesLock){lock=pagesLock;records=patchedPages;}
    else if(receiverRefineActive&&args->vp==receiverVnode&&receiverPagesLock){
        lock=receiverPagesLock;records=receiverPages;receiver=true;
    }
    if(!lock||!records)return FunctionCast(patched_apfs_verify,orig_apfs_verify)(args);
    IOLockLock(lock);
    const uint32_t vid=vnode_vid(args->vp);
    const bool same=receiver?(args->vp==receiverVnode&&vid==receiverVid):
                              (args->vp==bluetoothdVnode&&vid==bluetoothdVid);
    const bool needed=same&&BTLEAdv::holdsPatchedBytes(*records,uint64_t(args->foffset),args->buf,args->bufsize);
    IOLockUnlock(lock);
    if(!needed)return FunctionCast(patched_apfs_verify,orig_apfs_verify)(args);
    uint8_t *copy=static_cast<uint8_t*>(IOMalloc(args->bufsize));
    bool restored=false;int error;
    if(copy){
        memcpy(copy,args->buf,args->bufsize);
        IOLockLock(lock);
        // An epoch may have changed while allocating the independent copy.
        const bool stillSame=receiver?(args->vp==receiverVnode&&vid==receiverVid):
                                     (args->vp==bluetoothdVnode&&vid==bluetoothdVid);
        if(stillSame)restored=BTLEAdv::restoreOriginalBytes(*records,uint64_t(args->foffset),copy,args->bufsize)!=0;
        IOLockUnlock(lock);
        VerifyArgs copied=*args;copied.buf=copy;
        error=FunctionCast(patched_apfs_verify,orig_apfs_verify)(restored?&copied:args);
        IOFree(copy,args->bufsize);
    }else error=FunctionCast(patched_apfs_verify,orig_apfs_verify)(args);
    if(receiver)bumpCounter(restored&&!error?receiverVerifyRescues:receiverVerifyFailures);
    else bumpCounter(restored&&!error?verifyRescues:verifyRescueFailures);
    if(publishCall)thread_call_enter(publishCall);
    return error;
}

// Registry keys for the above, written from a thread call: the hooks run where a registry write isn't safe.
static void publishVerify(thread_call_param_t, thread_call_param_t) {
    uint32_t count = 0, full = 0;
    IOLockLock(pagesLock);
    count = uint32_t(patchedPages->count);
    full = patchedPages->full;
    IOLockUnlock(pagesLock);
    noteHook("BTLEAdvPatchedPages", count);
    noteHook("BTLEAdvPatchedPagesFull", full);
    noteHook("BTLEAdvVerifyRescues", __atomic_load_n(&verifyRescues, __ATOMIC_RELAXED));
    noteHook("BTLEAdvVerifyRevalidations", __atomic_load_n(&revalidations, __ATOMIC_RELAXED));
    noteHook("BTLEAdvVerifyRescueFailures", __atomic_load_n(&verifyRescueFailures, __ATOMIC_RELAXED));
    if(receiverPagesLock){
        IOLockLock(receiverPagesLock);
        const auto state=receiverRefine;const auto n=receiverPages->count;
        IOLockUnlock(receiverPagesLock);
        char text[576];
        snprintf(text,sizeof(text),"v2 layout=tail requested=%u active=%u integrityReady=%u uuid=%u payload=%u entry=%u pages=%llu payloadWrites=%llu entryWrites=%llu rejected=%llu revalidations=%u verifyRescues=%u verifyFailures=%u",
            receiverRefineRequested?1U:0U,receiverRefineActive?1U:0U,
            __atomic_load_n(&apfsVerifyReady,__ATOMIC_ACQUIRE)?1U:0U,state.uuid?1U:0U,state.payload?1U:0U,state.entry?1U:0U,
            static_cast<unsigned long long>(n),state.payloadWrites,state.entryWrites,state.rejected,
            __atomic_load_n(&receiverRevalidations,__ATOMIC_RELAXED),__atomic_load_n(&receiverVerifyRescues,__ATOMIC_RELAXED),
            __atomic_load_n(&receiverVerifyFailures,__ATOMIC_RELAXED));
        IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvReceiverRefine",text);
    }
}

// Intel's vendor ID is also on hubs and other devices. Without the controller's product name, it
// must at least be a wireless controller (USB class 0xE0).
static bool isIntelBluetooth(void *that) {
    auto *device = static_cast<IORegistryEntry *>(that);
    auto *vendor = OSDynamicCast(OSNumber, device->getProperty("idVendor"));
    if (!vendor || vendor->unsigned32BitValue() != 0x8087)
        return false;
    if (auto *name = OSDynamicCast(OSString, device->getProperty("USB Product Name")))
        return name->isEqualTo("Bluetooth USB Host Controller");
    auto *deviceClass = OSDynamicCast(OSNumber, device->getProperty("bDeviceClass"));
    return deviceClass && deviceClass->unsigned32BitValue() == 0xE0;
}

static IOReturn sendExtra(void *that, IOService *provider, const StandardUSB::DeviceRequest &request,
                          const uint8_t *bytes, size_t size, uint32_t timeout) {
    auto *extra = IOBufferMemoryDescriptor::withBytes(bytes, size, kIODirectionOut);
    if (!extra)
        return kIOReturnNoMemory;
    StandardUSB::DeviceRequest extraRequest = request;
    extraRequest.wLength = uint16_t(size);
    unsigned int extraLength = uint32_t(size);
    // Synchronous (no completion), so bounded: a stalled controller can't hold the thread forever.
    const uint32_t extraTimeout = timeout == 0 || timeout > kExtraTimeoutMS ? kExtraTimeoutMS : timeout;
    IOReturn result = extra->prepare(kIODirectionOut);
    if (result == kIOReturnSuccess) {
        observeCommandSubmission(that,bytes,size,size,BTLEAdv::CommandOrigin::Driver);
        result = FunctionCast(patched_device_request, orig_device_request)(that, provider, extraRequest, nullptr, extra,
                                                                           extraLength, nullptr, extraTimeout);
        extra->complete(kIODirectionOut);
    }
    extra->release();
    return result;
}

// Per set: requested interval range (ms), primary channel map (bits 37/38/39), TX power (dBm, 127 = no preference),
// primary PHY, enabled now, enable/disable counts. Then the last 16 commands: uptime ms, P (parameters: max interval
// ms, channels, TX power) or E/D (enable/disable, handle 255 = all sets, duration in 10 ms units).
static void publishAdvLog() {
    BTLEAdv::AdvLog copy;
    IOLockLock(hciLock);
    copy = advLog;
    IOLockUnlock(hciLock);
    char sets[600];
    size_t used = size_t(snprintf(sets, sizeof(sets), "params %u, enables %u, malformed %u:", copy.paramsSeen,
                                  copy.enablesSeen, copy.malformed));
    for (unsigned h = 0; h < BTLEAdv::kAdvLogSets && used < sizeof(sets); ++h) {
        const BTLEAdv::AdvSetParams &x = copy.sets[h];
        if (!x.known)
            continue;
        used += size_t(snprintf(sets + used, sizeof(sets) - used,
                                " h%u props 0x%x int %u.%u-%u.%u ms ch 0x%x tx %d phy %u %s (en %u dis %u);", h,
                                x.properties, x.intervalMin * 625 / 1000, (x.intervalMin * 625 / 100) % 10,
                                x.intervalMax * 625 / 1000, (x.intervalMax * 625 / 100) % 10, x.channelMap,
                                int(x.txPower), x.primaryPhy, x.enabled ? "on" : "off", x.enables, x.disables));
    }
    IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvAdvSets", sets);
    char ring[900];
    used = 0;
    const uint32_t total = copy.ringNext < BTLEAdv::kAdvLogRing ? copy.ringNext : BTLEAdv::kAdvLogRing;
    const uint32_t show = total < 16 ? total : 16;
    ring[0] = 0;
    for (uint32_t k = 0; k < show && used < sizeof(ring); ++k) {
        const BTLEAdv::AdvLogEntry &e = copy.ring[(copy.ringNext - show + k) % BTLEAdv::kAdvLogRing];
        if (e.kind == 'P')
            used += size_t(snprintf(ring + used, sizeof(ring) - used, " %u P h%u %u.%u ms ch 0x%x tx %d;", e.ms,
                                    e.handle, e.intervalMs10 / 10, e.intervalMs10 % 10, e.channelMap, int(e.txPower)));
        else
            used += size_t(snprintf(ring + used, sizeof(ring) - used, " %u %c h%u d%u;", e.ms, e.kind, e.handle,
                                    e.intervalMs10));
    }
    IORegistryEntry::getRegistryRoot()->setProperty("BTLEAdvAdvLog", ring);
}

// The USB API's asynchronous success means "queued", not "completed". Chain the
// dependent transfer from its completion, asynchronously as well: never wait on
// the USB workloop. The original completion is delivered after that chain with
// its original owner, parameter, status and byte count. This is USB ordering,
// not proof the controller accepted the HCI command.
// One existing system-owned HCI data request may use an owned, same-size copy.
// This creates no extra HCI transaction/completion and never edits borrowed memory.
static size_t copyWithdrawalCommand(bool configured,const uint8_t*prefix,size_t prefixLength,
                                    const StandardUSB::DeviceRequest&request,void*data,IOMemoryDescriptor*descriptor,
                                    uint8_t*out,size_t capacity){
    if(!configured||!prefix||prefixLength<3||prefix[0]!=0x37||prefix[1]!=0x20||request.wLength<7||request.wLength>BTLEAdv::kWithdrawalCommandMax||request.wLength>capacity||!out)return 0;
    if(data){lilu_os_memcpy(out,data,request.wLength);return request.wLength;}
    if(descriptor&&descriptor->getLength()>=request.wLength&&descriptor->prepare(kIODirectionOut)==kIOReturnSuccess){
        const auto read=descriptor->readBytes(0,out,request.wLength);descriptor->complete(kIODirectionOut);
        if(read==request.wLength)return request.wLength;
    }
    return 0;
}
struct WithdrawalRequest {
    IOUSBHostCompletion original{};IORegistryEntry*device{};IOService*provider{};
    IOBufferMemoryDescriptor*buffer{};uint16_t expected{};
};
static uint32_t withdrawalPending{};
static void freeWithdrawalRequest(WithdrawalRequest*p){
    if(p->buffer){p->buffer->complete(kIODirectionOut);p->buffer->release();}
    if(p->provider)p->provider->release();if(p->device)p->device->release();
    IOFree(p,sizeof(*p));__atomic_sub_fetch(&withdrawalPending,1,__ATOMIC_RELAXED);
}
static void noteWithdrawalCompletion(IOReturn status,uint32_t bytes,uint16_t expected){
    IOLockLock(hciLock);BTLEAdv::completeWithdrawal(withdrawalProbe,status==kIOReturnSuccess&&bytes==expected,uint32_t(status),bytes);IOLockUnlock(hciLock);
    thread_call_enter(reportTraceCall);
}
static void completedWithdrawal(void*owner,void*parameter,IOReturn status,uint32_t bytes){
    auto*p=static_cast<WithdrawalRequest*>(owner);const auto original=p->original;
    noteWithdrawalCompletion(status,bytes,p->expected);freeWithdrawalRequest(p);
    if(original.action)original.action(original.owner,parameter,status,bytes);
}
static IOReturn submitWithdrawalOrOriginal(void*that,IOService*provider,StandardUSB::DeviceRequest&request,void*data,
                                          IOMemoryDescriptor*descriptor,unsigned int&length,IOUSBHostCompletion*completion,
                                          uint32_t timeout,const BTLEAdv::WithdrawalPlan&plan){
    WithdrawalRequest*p=nullptr;
    if(__atomic_add_fetch(&withdrawalPending,1,__ATOMIC_RELAXED)==1){
        p=static_cast<WithdrawalRequest*>(IOMalloc(sizeof(WithdrawalRequest)));
        if(p){
            *p={};p->device=static_cast<IORegistryEntry*>(that);p->device->retain();p->provider=provider;if(provider)provider->retain();
            auto*buffer=IOBufferMemoryDescriptor::withBytes(plan.replacement,plan.length,kIODirectionOut);
            if(buffer&&buffer->prepare(kIODirectionOut)==kIOReturnSuccess){p->buffer=buffer;p->expected=plan.length;if(completion)p->original=*completion;}
            else{if(buffer)buffer->release();freeWithdrawalRequest(p);p=nullptr;}
        }else __atomic_sub_fetch(&withdrawalPending,1,__ATOMIC_RELAXED);
    }else __atomic_sub_fetch(&withdrawalPending,1,__ATOMIC_RELAXED);
    bool committed=false;
    if(p&&request.wLength==plan.length){IOLockLock(hciLock);committed=hciOwner==that&&BTLEAdv::commitWithdrawal(withdrawalProbe,plan,nowNanoseconds());IOLockUnlock(hciLock);}
    if(!committed){
        if(plan.continuation){IOLockLock(hciLock);withdrawalProbe.window.active=false;IOLockUnlock(hciLock);}
        if(p)freeWithdrawalRequest(p);else __atomic_add_fetch(&withdrawalAllocationFailures,1,__ATOMIC_RELAXED);
        observeCommandSubmission(that,plan.original,plan.length,request.wLength,BTLEAdv::CommandOrigin::System);
        return FunctionCast(patched_device_request,orig_device_request)(that,provider,request,data,descriptor,length,completion,timeout);
    }
    thread_call_enter(reportTraceCall);
    observeCommandSubmission(that,plan.replacement,plan.length,request.wLength,BTLEAdv::CommandOrigin::System);
    if(completion){
        auto wrapped=*completion;wrapped.owner=p;wrapped.action=completedWithdrawal;
        const IOReturn result=FunctionCast(patched_device_request,orig_device_request)(that,provider,request,nullptr,p->buffer,length,&wrapped,timeout);
        // Successful requests can complete inline; do not touch p afterwards.
        // A rejected submission has no completion, per IOUSBHost's contract.
        if(result!=kIOReturnSuccess){noteWithdrawalCompletion(result,length,p->expected);freeWithdrawalRequest(p);}
        return result;
    }
    const IOReturn result=FunctionCast(patched_device_request,orig_device_request)(that,provider,request,nullptr,p->buffer,length,nullptr,timeout);
    noteWithdrawalCompletion(result,length,p->expected);freeWithdrawalRequest(p);return result;
}

struct OrderedRequest {
    IOUSBHostCompletion original;
    IORegistryEntry *device;
    IOService *provider;
    StandardUSB::DeviceRequest request;
    BTLEAdv::Action action;
    BTLEAdv::OrderToken token;
    IOBufferMemoryDescriptor *extra;
    void *parameter;
    IOReturn status;
    uint32_t bytes, timeout;
};
static uint32_t orderedPending {}, orderedQueued {}, orderedDone {}, orderedStale {}, orderedFailures {}, orderedFallbacks {};
static constexpr uint32_t kOrderedLimit = 16;

static bool currentOrderedRequest(OrderedRequest *pending) {
    IOLockLock(hciLock);
    const bool current = hciOwner == pending->device && BTLEAdv::orderCurrent(orderState, pending->token);
    IOLockUnlock(hciLock);
    return current;
}
static void failedOrderedRequest(OrderedRequest *pending) {
    IOLockLock(hciLock);
    if (hciOwner == pending->device && BTLEAdv::orderCurrent(orderState, pending->token) &&
        pending->action.sendSetAddress) {
        const uint32_t bit = 1U << pending->action.output[3];
        hciState.addressedSets &= ~bit;
        hciState.checkAtEnable |= bit;
    }
    IOLockUnlock(hciLock);
    noteHook("BTLEAdvOrderFailures", bumpCounter(orderedFailures));
    noteHook("BTLEAdvExtraFailures", bumpCounter(extraFailures));
}
static void freeOrderedRequest(OrderedRequest *pending) {
    // The caller keeps its own buffer until its original completion; it isn't
    // used here. Only the dependent transfer's descriptor is ours.
    if (pending->extra) {
        pending->extra->complete(kIODirectionOut);
        pending->extra->release();
    }
    if (pending->provider) pending->provider->release();
    pending->device->release();
    IOFree(pending, sizeof(*pending));
    __atomic_sub_fetch(&orderedPending, 1, __ATOMIC_RELAXED);
}
static void finishOrderedRequest(OrderedRequest *pending) {
    const auto original = pending->original;
    void *parameter = pending->parameter;
    const IOReturn status = pending->status;
    const uint32_t bytes = pending->bytes;
    freeOrderedRequest(pending);
    noteHook("BTLEAdvOrderCompleted", bumpCounter(orderedDone));
    if (original.action)
        original.action(original.owner, parameter, status, bytes);
}
static void completedOrderedExtra(void *owner, void *, IOReturn status, uint32_t bytes) {
    auto *pending = static_cast<OrderedRequest *>(owner);
    noteHook("BTLEAdvOrderExtraStatus", uint32_t(status));
    noteHook("BTLEAdvOrderExtraBytes", bytes);
    if (status == kIOReturnSuccess && bytes == pending->action.outputLength) {
        noteHook("BTLEAdvExtraCommands", bumpCounter(extraCommands));
        if (pending->action.sendSetAddress)
            noteHook("BTLEAdvSetAddresses", bumpCounter(setAddresses));
    } else {
        failedOrderedRequest(pending);
    }
    finishOrderedRequest(pending);
}
static void completedOrderedOriginal(void *owner, void *parameter, IOReturn status, uint32_t bytes) {
    auto *pending = static_cast<OrderedRequest *>(owner);
    pending->parameter = parameter;
    pending->status = status;
    pending->bytes = bytes;
    noteHook("BTLEAdvOrderOriginalStatus", uint32_t(status));
    noteHook("BTLEAdvOrderOriginalBytes", bytes);
    noteHook("BTLEAdvOrderOriginalExpected", pending->request.wLength);
    if (status != kIOReturnSuccess || bytes != pending->request.wLength) {
        failedOrderedRequest(pending);
        finishOrderedRequest(pending);
        return;
    }
    if (!currentOrderedRequest(pending)) {
        noteHook("BTLEAdvOrderStale", bumpCounter(orderedStale));
        finishOrderedRequest(pending);
        return;
    }
    auto *extra = IOBufferMemoryDescriptor::withBytes(pending->action.output, pending->action.outputLength, kIODirectionOut);
    if (!extra || extra->prepare(kIODirectionOut) != kIOReturnSuccess) {
        if (extra) extra->release();
        failedOrderedRequest(pending);
        finishOrderedRequest(pending);
        return;
    }
    pending->extra = extra;
    auto request = pending->request;
    request.wLength = uint16_t(pending->action.outputLength);
    unsigned int length = uint32_t(pending->action.outputLength);
    IOUSBHostCompletion completion {pending, completedOrderedExtra, nullptr};
    observeCommandSubmission(pending->device,pending->action.output,pending->action.outputLength,pending->action.outputLength,BTLEAdv::CommandOrigin::Driver);
    const IOReturn submitted = FunctionCast(patched_device_request, orig_device_request)(pending->device, pending->provider,
        request, nullptr, extra, length, &completion, pending->timeout);
    // USB may complete inline. On success pending can already have been freed;
    // do not touch it again. A rejected submission has no completion, per API.
    if (submitted != kIOReturnSuccess) {
        failedOrderedRequest(pending);
        finishOrderedRequest(pending);
    }
}
static OrderedRequest *newOrderedRequest(void *that, IOService *provider, const StandardUSB::DeviceRequest &request,
                                         const IOUSBHostCompletion &completion, const BTLEAdv::Action &action,
                                         const BTLEAdv::OrderToken &token, uint32_t timeout) {
    if (__atomic_add_fetch(&orderedPending, 1, __ATOMIC_RELAXED) > kOrderedLimit) {
        __atomic_sub_fetch(&orderedPending, 1, __ATOMIC_RELAXED);
        return nullptr;
    }
    auto *pending = static_cast<OrderedRequest *>(IOMalloc(sizeof(OrderedRequest)));
    if (!pending) {
        __atomic_sub_fetch(&orderedPending, 1, __ATOMIC_RELAXED);
        return nullptr;
    }
    *pending = {};
    pending->original = completion;
    pending->device = static_cast<IORegistryEntry *>(that);
    pending->device->retain();
    pending->provider = provider;
    if (provider) provider->retain();
    pending->request = request;
    pending->action = action;
    pending->token = token;
    pending->timeout = timeout == 0 || timeout > kExtraTimeoutMS ? kExtraTimeoutMS : timeout;
    return pending;
}

// Immutable native0x2037 transformation. No additional commands or fabricated
// completions: an unsent allocation/stale failure is an honest submit error.
struct PresenceOrderRequest {
    IORegistryEntry*device{};IOService*provider{};IOBufferMemoryDescriptor*buffer{};
    IOUSBHostCompletion original{};uint32_t expected{};
};
static void freePresenceOrderRequest(PresenceOrderRequest*p){
    if(p->buffer){p->buffer->complete(kIODirectionOut);p->buffer->release();}
    if(p->provider)p->provider->release();p->device->release();IOFree(p,sizeof(*p));
    __atomic_sub_fetch(&presenceWritesPending,1,__ATOMIC_RELAXED);
}
static void notePresenceOrderUSB(IOReturn status,uint32_t bytes,uint32_t expected){
    IOLockLock(hciLock);++presenceOrderState.stats.USBCompleted;
    if(status!=kIOReturnSuccess||bytes!=expected)++presenceOrderState.stats.USBFailed;
    IOLockUnlock(hciLock);if(reportTraceCall)thread_call_enter(reportTraceCall);
}
static IOReturn failedPresenceOrderSubmit(unsigned int&length,IOReturn result){
    IOLockLock(hciLock);++presenceOrderState.stats.resourceFailed;IOLockUnlock(hciLock);
    length=0;if(reportTraceCall)thread_call_enter(reportTraceCall);return result;
}
static void completedPresenceOrder(void*owner,void*parameter,IOReturn status,uint32_t bytes){
    auto*p=static_cast<PresenceOrderRequest*>(owner);const auto original=p->original;
    notePresenceOrderUSB(status,bytes,p->expected);freePresenceOrderRequest(p);
    if(original.action)original.action(original.owner,parameter,status,bytes);
}
static IOReturn submitPresenceOrder(void*that,IOService*provider,StandardUSB::DeviceRequest&request,void*data,
        IOMemoryDescriptor*descriptor,unsigned int&length,IOUSBHostCompletion*completion,uint32_t timeout,
        const BTLEAdv::PresenceOrderPlan&plan){
    if(request.wLength!=plan.length)return failedPresenceOrderSubmit(length,kIOReturnBadArgument);
    if(!plan.changed){
        IOLockLock(hciLock);const bool accepted=hciOwner==that&&BTLEAdv::commitPresenceOrder(presenceOrderState,plan,nowNanoseconds());IOLockUnlock(hciLock);
        if(!accepted)return failedPresenceOrderSubmit(length,kIOReturnNotReady);
        observeCommandSubmission(that,plan.original,plan.length,request.wLength,BTLEAdv::CommandOrigin::System);
        if(reportTraceCall)thread_call_enter(reportTraceCall);
        return FunctionCast(patched_device_request,orig_device_request)(that,provider,request,data,descriptor,length,completion,timeout);
    }
    if(__atomic_add_fetch(&presenceWritesPending,1,__ATOMIC_RELAXED)>4){
        __atomic_sub_fetch(&presenceWritesPending,1,__ATOMIC_RELAXED);return failedPresenceOrderSubmit(length,kIOReturnNoResources);
    }
    auto*p=static_cast<PresenceOrderRequest*>(IOMalloc(sizeof(PresenceOrderRequest)));
    if(!p){__atomic_sub_fetch(&presenceWritesPending,1,__ATOMIC_RELAXED);return failedPresenceOrderSubmit(length,kIOReturnNoMemory);}
    *p={};p->device=static_cast<IORegistryEntry*>(that);p->device->retain();p->provider=provider;if(provider)provider->retain();p->expected=plan.length;if(completion)p->original=*completion;
    auto*buffer=IOBufferMemoryDescriptor::withBytes(plan.replacement,plan.length,kIODirectionOut);
    if(!buffer){freePresenceOrderRequest(p);return failedPresenceOrderSubmit(length,kIOReturnNoMemory);}
    const auto prepared=buffer->prepare(kIODirectionOut);
    if(prepared!=kIOReturnSuccess){buffer->release();freePresenceOrderRequest(p);return failedPresenceOrderSubmit(length,prepared);}
    p->buffer=buffer;
    IOLockLock(hciLock);const bool accepted=hciOwner==that&&BTLEAdv::commitPresenceOrder(presenceOrderState,plan,nowNanoseconds());IOLockUnlock(hciLock);
    if(!accepted){freePresenceOrderRequest(p);return failedPresenceOrderSubmit(length,kIOReturnNotReady);}
    observeCommandSubmission(that,plan.replacement,plan.length,request.wLength,BTLEAdv::CommandOrigin::System);
    if(reportTraceCall)thread_call_enter(reportTraceCall);
    if(completion){
        auto wrapped=*completion;wrapped.owner=p;wrapped.action=completedPresenceOrder;
        const auto result=FunctionCast(patched_device_request,orig_device_request)(that,provider,request,nullptr,p->buffer,length,&wrapped,timeout);
        // Success may have completed/freed inline. Rejected calls have no callback.
        if(result!=kIOReturnSuccess){notePresenceOrderUSB(result,length,p->expected);freePresenceOrderRequest(p);}
        return result;
    }
    const auto result=FunctionCast(patched_device_request,orig_device_request)(that,provider,request,nullptr,p->buffer,length,nullptr,timeout);
    notePresenceOrderUSB(result,length,p->expected);freePresenceOrderRequest(p);return result;
}

static IOReturn patched_device_request(void *that, IOService *provider, StandardUSB::DeviceRequest &request, void *data,
                                       IOMemoryDescriptor *descriptor, unsigned int &length,
                                       IOUSBHostCompletion *completion, uint32_t timeout) {
    uint8_t hci[32] = {};
    size_t hciLength = 0;
    uint8_t withdrawalBytes[BTLEAdv::kWithdrawalCommandMax]{};
    size_t withdrawalLength=0;
    BTLEAdv::WithdrawalPlan withdrawalPlan{};bool haveWithdrawalPlan=false;
    BTLEAdv::PresenceOrderPlan presencePlan{};bool havePresencePlan=false,rejectPresenceCapture=false;
    // Every USB device comes through here, so only look at the Intel Bluetooth controller.
    // Class requests to the device carry HCI commands; bRequest isn't reliable for this.
    // HCI commands are class requests, host to device, addressed to the device (or its interface).
    if (hciLock && (request.bmRequestType == 0x20 || request.bmRequestType == 0x21) && isIntelBluetooth(that)) {
        if (data) {
            hciLength = min(size_t(request.wLength), sizeof(hci));
            lilu_os_memcpy(hci, data, hciLength);
        } else if (descriptor && descriptor->prepare(kIODirectionOut) == kIOReturnSuccess) {
            hciLength = min(size_t(request.wLength), min(size_t(descriptor->getLength()), sizeof(hci)));
            descriptor->readBytes(0, hci, hciLength);
            descriptor->complete(kIODirectionOut);
        }
    }
    withdrawalLength=copyWithdrawalCommand(withdrawalConfigured||traceCommandFlow||presenceOrderEnabled,hci,hciLength,request,data,descriptor,withdrawalBytes,sizeof(withdrawalBytes));
    bool legacyScanAddress = false;
    unsigned remoteReads = 0;
    BTLEAdv::Action action {};
    BTLEAdv::OrderToken token {};
    if (hciLength) {
        bool traceChanged = false;
        IOLockLock(hciLock);
        // A different controller than last time starts from nothing.
        if (hciOwner != that) {
            if(withdrawalConfigured)BTLEAdv::invalidateWithdrawal(withdrawalProbe);
            if(presenceOrderEnabled)BTLEAdv::resetPresenceOrder(presenceOrderState,nowNanoseconds());
            if (traceAddresses) {
                BTLEAdv::traceControllerChanged(addressTrace);
                traceChanged = true;
            }
            if (orderAsync) BTLEAdv::invalidateOrder(orderState);
            resetReportTrace();
            hciState = BTLEAdv::State{};
            hciOwner = that;
            // A different controller object (re-enumerated, or a second one): any pending duplicates
            // belonged to the old one (audit BT02). The pipe is kept: it's created before the controller's
            // first command, so forgetting it here left the data-length fix off for good (#71). A new
            // controller's pipe replaces it when that pipe is created.
            if (lengthLock) {
                IOSimpleLockLock(lengthLock);
                const uint32_t expired = lengthState.expired, aborts = lengthState.aborts;
                lengthState = BTLEAdv::DataLengthState{};
                lengthState.expired = expired;
                lengthState.aborts = aborts;
                IOSimpleLockUnlock(lengthLock);
            }
        }
        if(withdrawalConfigured){
            const auto now=nowNanoseconds();BTLEAdv::noteWithdrawalIntent(withdrawalProbe,hci,hciLength,request.wLength,now);
            if(withdrawalLength)haveWithdrawalPlan=BTLEAdv::planWithdrawal(withdrawalProbe,withdrawalBytes,withdrawalLength,request.wLength,now,withdrawalPlan);
            else if(hciLength>=3&&hci[0]==0x37&&hci[1]==0x20)BTLEAdv::invalidateWithdrawal(withdrawalProbe);
        }
        if(presenceOrderEnabled){
            if(withdrawalLength)havePresencePlan=BTLEAdv::planPresenceOrder(presenceOrderState,withdrawalBytes,withdrawalLength,request.wLength,nowNanoseconds(),presencePlan);
            else if(hciLength>=4&&hci[0]==0x37&&hci[1]==0x20&&hci[3]<32&&presenceOrderState.sets[hci[3]].key<BTLEAdv::kPresenceOrderKeys){
                ++presenceOrderState.stats.resourceFailed;rejectPresenceCapture=true;
            }
        }
        if (traceAddresses)
            traceChanged = BTLEAdv::traceAddressCommand(addressTrace, hci, hciLength, nowNanoseconds()) || traceChanged;
        if (traceReports && hciLength>=3 && hci[0]==3 && hci[1]==0x0c && hci[2]==0)
            resetReportTrace();
        legacyScanAddress = BTLEAdv::wantsLegacyScanAddress(hciState, hci, hciLength);
        BTLEAdv::notePrivacy(privacyStats, hci, hciLength);
        privacyChanged = true;
        if (orderAsync) BTLEAdv::noteOrderCommand(orderState, hci, hciLength);
        action = BTLEAdv::onCommand(hciState, hci, hciLength, patchScanning);
        if (advLogOn)
            advLog.onCommand(hci, hciLength, nowNanoseconds() / 1000000ULL);
        if (orderAsync && (action.sendSetAddress || action.sendEventMask))
            token = BTLEAdv::orderToken(orderState, action);
        IOLockUnlock(hciLock);
        if (traceChanged && addressTraceCall)
            thread_call_enter(addressTraceCall);
        if (lengthLock) {
            const uint64_t now = nowNanoseconds();
            IOSimpleLockLock(lengthLock);
            remoteReads = BTLEAdv::extraRemoteReads(lengthState, hci, hciLength, now);
            IOSimpleLockUnlock(lengthLock);
        }
    }
    if (completion && (remoteReads || legacyScanAddress || action.sendSetAddress || action.sendEventMask ||
                       action.beforeCount))
        noteHook("BTLEAdvAsyncSeen", bumpCounter(asyncSeen));
    for (unsigned i = 0; i < remoteReads; ++i) {
        // Sent before the real command, as IntelBTPatcher does: the three completions carry the
        // same features, so the first one reaches bluetoothd unchanged and the other two are
        // rewritten into the events it's missing.
        if (sendExtra(that, provider, request, hci, hciLength, timeout) != kIOReturnSuccess) {
            IOSimpleLockLock(lengthLock);
            BTLEAdv::forgetRemoteRead(lengthState, hci, hciLength);
            IOSimpleLockUnlock(lengthLock);
            noteHook("BTLEAdvLengthFailures", bumpCounter(lengthFailures));
        }
    }
    if (legacyScanAddress) {
        // IntelBTPatcher's workaround, sent before the scan command like the original.
        uint8_t fixed[9] = {0x05, 0x20, 0x06};
        lilu_os_memcpy(fixed + 3, BTLEAdv::kFixedPatcherAddress, 6);
        sendExtra(that, provider, request, fixed, sizeof(fixed), timeout);
    }
    // A set's address again right before its first enable (#102), in order with the enable: sent from this thread
    // before the enable itself. One that doesn't go out is put back, so the next enable tries again.
    for (unsigned i = 0; i < action.beforeCount; ++i) {
        const IOReturn sent = sendExtra(that, provider, request, action.before[i], sizeof(action.before[i]), timeout);
        if (sent == kIOReturnSuccess) {
            noteHook("BTLEAdvExtraCommands", ++extraCommands);
            noteHook("BTLEAdvEnableAddresses", ++enableAddresses);
        } else {
            IOLockLock(hciLock);
            if (hciOwner == that)
                hciState.checkAtEnable |= 1U << action.beforeHandle[i];
            IOLockUnlock(hciLock);
            noteHook("BTLEAdvExtraFailures", ++extraFailures);
        }
    }
    static bool sawCommand {};
    if (hciLength >= 3 && !sawCommand) {
        sawCommand = true;
        noteHook("BTLEAdvFirstRequest", request.bRequest);
    }
    if (orderAsync && completion && (action.sendSetAddress || action.sendEventMask)) {
        auto *pending = newOrderedRequest(that, provider, request, *completion, action, token, timeout);
        if (pending) {
            IOUSBHostCompletion chained {*completion};
            chained.owner = pending;
            chained.action = completedOrderedOriginal;
            noteHook("BTLEAdvOrderQueued", bumpCounter(orderedQueued));
            if(hciLength>=3)observeCommandSubmission(that,hci,hciLength,request.wLength,BTLEAdv::CommandOrigin::System);
            const IOReturn submitted = FunctionCast(patched_device_request, orig_device_request)(that, provider,
                request, data, descriptor, length, &chained, timeout);
            // Same inline-completion rule as the dependent submission above.
            if (submitted != kIOReturnSuccess) {
                failedOrderedRequest(pending);
                freeOrderedRequest(pending);
            }
            return submitted;
        }
        // Resource exhaustion keeps the established path available, and is
        // visible rather than silently claiming all requests were ordered.
        noteHook("BTLEAdvOrderFallbacks", bumpCounter(orderedFallbacks));
    }
    IOReturn result;
    if(rejectPresenceCapture){length=0;return kIOReturnIOError;}
    if(havePresencePlan)result=submitPresenceOrder(that,provider,request,data,descriptor,length,completion,timeout,presencePlan);
    else if(haveWithdrawalPlan)result=submitWithdrawalOrOriginal(that,provider,request,data,descriptor,length,completion,timeout,withdrawalPlan);
    else{
        if(hciLength>=3)observeCommandSubmission(that,withdrawalLength?withdrawalBytes:hci,withdrawalLength?withdrawalLength:hciLength,request.wLength,BTLEAdv::CommandOrigin::System);
        result=FunctionCast(patched_device_request, orig_device_request)(that, provider, request, data, descriptor, length, completion, timeout);
    }
    if (advLogOn && hciLength >= 3) {
        const uint16_t op = uint16_t(hci[0] | hci[1] << 8);
        if (op == BTLEAdv::kOpLeSetExtAdvParams || op == BTLEAdv::kOpLeSetExtAdvEnable)
            publishAdvLog();
    }
    if (hciLength >= 3 && privacyChanged) {
        const uint16_t op = uint16_t(hci[0] | hci[1] << 8);
        if (op == BTLEAdv::kOpLeAddResolving || op == BTLEAdv::kOpLeAddressResolution ||
            op == BTLEAdv::kOpLeCreateConnection || op == BTLEAdv::kOpLeExtCreateConnection) {
            IOLockLock(hciLock);
            const BTLEAdv::PrivacyStats p = privacyStats;
            privacyChanged = false;
            IOLockUnlock(hciLock);
            noteHook("BTLEAdvResolvingAdds", p.resolvingAdds);
            noteHook("BTLEAdvResolutionOn", p.resolutionOn);
            noteHook("BTLEAdvResolutionOff", p.resolutionOff);
            noteHook("BTLEAdvResolutionEnabled", p.resolutionEnabled ? 1 : 0);
            noteHook("BTLEAdvConnectsPublic", p.connects[0]);
            noteHook("BTLEAdvConnectsRandom", p.connects[1]);
            noteHook("BTLEAdvConnectsIdentity", p.connects[2] + p.connects[3]);
            noteHook("BTLEAdvConnectsNoResolution", p.connectsWithoutResolution);
        }
    }
    if (action.sendSetAddress || action.sendEventMask) {
        // Only after the command it depends on was accepted. A set address that didn't go out is
        // forgotten, so the next parameters command for that set tries again.
        const IOReturn extra = result == kIOReturnSuccess ?
            sendExtra(that, provider, request, action.output, action.outputLength, timeout) : result;
        if (action.sendSetAddress && extra != kIOReturnSuccess) {
            IOLockLock(hciLock);
            if (hciOwner == that)
                hciState.addressedSets &= ~(1U << action.output[3]);
            IOLockUnlock(hciLock);
        }
        if (extra == kIOReturnSuccess) {
            noteHook("BTLEAdvExtraCommands", ++extraCommands);
            if (action.sendSetAddress)
                noteHook("BTLEAdvSetAddresses", ++setAddresses);
        } else {
            noteHook("BTLEAdvExtraFailures", ++extraFailures);
        }
    }
    return result;
}

// The controller's events arrive on its interrupt IN pipe, and only the pipe object can be used
// to wrap them, so it's remembered when it's created. Anything else on the bus is left alone.
static void captureInterruptPipe(void *that, StandardUSB::EndpointDescriptor const *descriptor, IOUSBHostDevice *device) {
    if (!descriptor || !device || !isIntelBluetooth(device))
        return;
    // The endpoint is picked apart by hand: StandardUSB::getEndpointType/getEndpointDirection are
    // exports of IOUSBHostFamily, and OpenCore's prelinker resolves them to 0 (RIP-relative
    // overflow), which makes injection fail. The descriptor is the 7-byte USB layout:
    // bEndpointAddress (offset 2, bit 7 = direction in), bmAttributes (offset 3, bits 0-1 = type).
    auto *bytes = reinterpret_cast<const uint8_t *>(descriptor);
    if (bytes[2] & 0x80 && (bytes[3] & 0x03) == 0x03) {
        interruptPipe = that;
        // Shows in reports that the fix has a pipe to work with (#71).
        noteHook("BTLEAdvEventPipes", bumpCounter(eventPipes));
    }
}

// The pipe is created through one of two overloads, depending on the macOS version.
static bool patched_init_pipe(void *that, StandardUSB::EndpointDescriptor const *descriptor,
                              StandardUSB::SuperSpeedEndpointCompanionDescriptor const *companion, void *controller,
                              IOUSBHostDevice *device, void *interface, unsigned char a7, unsigned short a8) {
    const bool result = FunctionCast(patched_init_pipe, orig_init_pipe)(that, descriptor, companion, controller, device,
                                                                        interface, a7, a8);
    captureInterruptPipe(that, descriptor, device);
    return result;
}

static bool patched_init_pipe_config(void *that, StandardUSB::EndpointDescriptor const *descriptor,
                                     StandardUSB::ConfigurationDescriptor const *config, void *controller,
                                     IOUSBHostDevice *device, void *interface, unsigned char a7, unsigned short a8) {
    const bool result = FunctionCast(patched_init_pipe_config, orig_init_pipe_config)(that, descriptor, config, controller,
                                                                                      device, interface, a7, a8);
    captureInterruptPipe(that, descriptor, device);
    return result;
}

// A completion owns the caller's closure, so the original one is kept here while ours runs.
struct DelayedCompletion {
    IOUSBHostCompletion original;
    IOMemoryDescriptor *buffer;
    IOUSBHostCompletion wrapped;    // what the USB stack is given (audit BT01)
    bool rewriteLength, traceIncoming;
    uint64_t traceEpoch;
};

// Publishes a counter that changed, outside the spinlock (a registry write allocates).
static void noteChanged(const char *key, uint32_t value, uint32_t &seen) {
    if (value != __atomic_load_n(&seen, __ATOMIC_RELAXED)) {
        __atomic_store_n(&seen, value, __ATOMIC_RELAXED);
        noteHook(key, value);
    }
}

static void rewriteCompletion(void *owner, void *parameter, IOReturn status, uint32_t bytesTransferred) {
    auto *delayed = static_cast<DelayedCompletion *>(owner);
    IOMemoryDescriptor *buffer = delayed->buffer;
    if (delayed->traceIncoming) {
        observeReportCompletion(buffer,status,bytesTransferred,delayed->traceEpoch);
        if (legacyRx) {
            IOSimpleLockLock(reportLock);
            const bool currentEpoch=delayed->traceEpoch==reportTrace.summary.epochs;
            IOSimpleLockUnlock(reportLock);
            if (currentEpoch) normalizeLegacyCompletion(buffer,status,bytesTransferred);
        }
    }
    if (delayed->rewriteLength) {
        // readBytes() and writeBytes() need the descriptor wired, and only a hold this call took is known to
        // be there: touching a buffer this call couldn't prepare panics with "IOGMD: not wired for the
        // IODMACommand" (PR #61). Before, a refused prepare() was assumed to mean "already prepared on
        // Tahoe", which was never tested; PR #61's Tahoe test shows prepare() succeeds. A hold taken here is
        // also the only one released here.
        const bool held = status == kIOReturnSuccess && buffer &&
            buffer->getLength() >= BTLEAdv::kDataLengthEventLength &&
            buffer->prepare(kIODirectionInOut) == kIOReturnSuccess;
        bool abort = !held;
        if (held) {
            // Events shorter than 6 bytes can't be the one rewritten; they pass through untouched.
            if (bytesTransferred >= 6) {
                uint8_t event[32] = {};
                const size_t size = min(size_t(bytesTransferred), sizeof(event));
                buffer->readBytes(0, event, size);
                IOSimpleLockLock(lengthLock);
                const size_t rewritten = BTLEAdv::rewriteEvent(lengthState, event, size);
                IOSimpleLockUnlock(lengthLock);
                // writeBytes returns the number of bytes written, not an IOReturn. The shrunk size may only
                // be claimed when every rewritten byte is really in the buffer: forwarding the original
                // size leaves stale feature bytes behind, which the stack parses as garbage events and
                // bluetoothd takes the parser desync as fatal (reason 607).
                if (rewritten != size) {
                    if (buffer->writeBytes(0, event, rewritten) == rewritten) {
                        bytesTransferred = uint32_t(rewritten);
                        noteHook("BTLEAdvLengthRewrites", bumpCounter(lengthRewrites));
                    } else {
                        noteHook("BTLEAdvLengthFailures", bumpCounter(lengthFailures));
                        abort = true;   // a duplicate that can't be rewritten can't be waited for either
                    }
                }
            }
            buffer->complete(kIODirectionInOut);
        }
        if (abort) {
            // Nothing could be rewritten into this read (failed transfer, no hold of our own, short write):
            // drop the pending round so no further read is wrapped for it (PR #61).
            IOSimpleLockLock(lengthLock);
            BTLEAdv::abortLinks(lengthState);
            const uint32_t aborts = lengthState.aborts;
            IOSimpleLockUnlock(lengthLock);
            noteChanged("BTLEAdvLengthAborts", aborts, lengthAbortsSeen);
        }
    } // only the existing HID length-fix path may rewrite events or abort its rounds.
    const IOUSBHostCompletion original = delayed->original;
    if (delayed->traceIncoming) __atomic_sub_fetch(&reportReadsPending,1,__ATOMIC_RELAXED);
    IOFree(delayed, sizeof(*delayed));
    if (original.action)
        original.action(original.owner, parameter, status, bytesTransferred);
}

static IOReturn patched_pipe_io(void *that, IOMemoryDescriptor *dataBuffer, uint32_t bytesTransferred,
                                IOUSBHostCompletion *completion, uint32_t completionTimeoutMs) {
    bool wrap = false;
    if (completion && dataBuffer && lengthLock && that == interruptPipe) {
        const uint64_t now = nowNanoseconds();
        const size_t bufferLength = dataBuffer->getLength();
        IOSimpleLockLock(lengthLock);
        // Only while a link waits, for a buffer that can hold the rewritten event, and at most
        // kMaxWrappedReads per round (PR #61). Entries expire after 2 s (audit BT03).
        wrap = BTLEAdv::wrapRead(lengthState, now, bufferLength);
        const uint32_t expired = lengthState.expired, aborts = lengthState.aborts;
        IOSimpleLockUnlock(lengthLock);
        // Their own counters: BTLEAdvLengthFailures counts copies that couldn't be sent or written back.
        noteChanged("BTLEAdvLengthExpired", expired, lengthExpiredSeen);
        noteChanged("BTLEAdvLengthAborts", aborts, lengthAbortsSeen);
    }
    bool trace=traceReports && completion && dataBuffer && that==interruptPipe;
    if (trace && __atomic_add_fetch(&reportReadsPending,1,__ATOMIC_RELAXED)>kReportReadsLimit) {
        __atomic_sub_fetch(&reportReadsPending,1,__ATOMIC_RELAXED);
        trace=false;
        noteHook("BTLEAdvReportWrapFailures",bumpCounter(reportWrapFailures));
    }
    if (wrap || trace) {
        auto *delayed = static_cast<DelayedCompletion *>(IOMalloc(sizeof(DelayedCompletion)));
        if (delayed) {
            // The caller's completion is never modified: ours is a copy held in the same allocation, so
            // a caller that reuses its structure can't send a read pointing at a freed wrapper, and a
            // failed submit leaves the caller's structure as it was (audit BT01).
            delayed->rewriteLength = wrap;
            delayed->traceIncoming = trace;
            delayed->traceEpoch = 0;
            if (trace) {
                IOSimpleLockLock(reportLock);
                delayed->traceEpoch=reportTrace.summary.epochs;
                IOSimpleLockUnlock(reportLock);
            }
            delayed->original = *completion;
            delayed->buffer = dataBuffer;
            delayed->wrapped = *completion;
            delayed->wrapped.action = rewriteCompletion;
            delayed->wrapped.owner = delayed;
            const IOReturn result = FunctionCast(patched_pipe_io, orig_pipe_io)(that, dataBuffer, bytesTransferred,
                                                                                &delayed->wrapped, completionTimeoutMs);
            // A refused submit never calls the completion, so nothing else would free this. That is the
            // documented contract: IOUSBHostIOSource::io (which IOUSBHostPipe::io refers to) returns
            // "kIOReturnSuccess if the completion will be called in the future, otherwise error" (audit V-2).
            if (result != kIOReturnSuccess) {
                if (trace) __atomic_sub_fetch(&reportReadsPending,1,__ATOMIC_RELAXED);
                IOFree(delayed, sizeof(*delayed));
            }
            return result;
        }
        if (trace) {
            __atomic_sub_fetch(&reportReadsPending,1,__ATOMIC_RELAXED);
            noteHook("BTLEAdvReportWrapFailures",bumpCounter(reportWrapFailures));
        }
    }
    return FunctionCast(patched_pipe_io, orig_pipe_io)(that, dataBuffer, bytesTransferred, completion, completionTimeoutMs);
}

static const char *usbHostPaths[] {"/System/Library/Extensions/IOUSBHostFamily.kext/Contents/MacOS/IOUSBHostFamily"};
static KernelPatcher::KextInfo usbHostInfo {"com.apple.iokit.IOUSBHostFamily", usbHostPaths, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded};
static const char *apfsPaths[] {"/System/Library/Extensions/apfs.kext/Contents/MacOS/apfs"};
static KernelPatcher::KextInfo apfsInfo {"com.apple.filesystems.apfs", apfsPaths, 1, {true}, {}, KernelPatcher::KextInfo::Unloaded};

static const char *bootargOff[] = {"-btleadvoff"};
static const char *bootargDebug[] = {"-btleadvdbg"};
static const char *bootargBeta[] = {"-btleadvbeta"};

PluginConfiguration ADDPR(config) {
    xStringify(PRODUCT_NAME),
    parseModuleVersion(xStringify(MODULE_VERSION)),
    LiluAPI::AllowNormal | LiluAPI::AllowInstallerRecovery | LiluAPI::AllowSafeMode,
    bootargOff, arrsize(bootargOff),
    bootargDebug, arrsize(bootargDebug),
    bootargBeta, arrsize(bootargBeta),
    // Lilu disables a plugin outside this range. Each build declares only its own macOS version:
    // before 0.8.3 the Sequoia build declared Tahoe here too, so Lilu never started it on Sequoia.
#if defined(BTLEADV_SONOMA)
    KernelVersion::Sonoma,
    KernelVersion::Sonoma,
#elif defined(BTLEADV_SEQUOIA)
    KernelVersion::Sequoia,
    KernelVersion::Sequoia,
#else
    KernelVersion::Tahoe,
    KernelVersion::Tahoe,
#endif
    []() {
        // Off unless asked for, so this kext can sit in the EFI doing nothing.
        if (!checkKernelArgument("-btleadv"))
            return;
        // Advertising alone, to compare with both.
        patchScanning = !checkKernelArgument("-btlenoscan");
        patchDuplicateFilter = checkKernelArgument("-btleadvnodupfilter");
        {
            uint32_t sched = 0;
            advLogOn = checkKernelArgument("-btleadvlog") ||
                (PE_parse_boot_argn("itlawdlsched", &sched, sizeof(sched)) && (sched & 2));
        }
        orderAsync = checkKernelArgument("-btleadvordered");
        registerServicePageObservation();
        // For the integrity check of bluetoothd's patched pages (#62). Without any of these it stays off and the
        // pages are patched as before.
        pagesLock = IOLockAlloc();
        patchedPages = static_cast<BTLEAdv::PatchedPages *>(IOMalloc(sizeof(BTLEAdv::PatchedPages)));
        pageScratch = static_cast<uint8_t *>(IOMalloc(PAGE_SIZE));
        if (patchedPages)
            memset(patchedPages, 0, sizeof(BTLEAdv::PatchedPages));
        if (pagesLock && patchedPages && pageScratch)
            publishCall = thread_call_allocate(publishVerify, nullptr);
        if (!pagesLock || !patchedPages || !pageScratch || !publishCall) {
            SYSLOG("btleadv", "no memory for the integrity check fix, it stays off");
            if (patchedPages)
                IOFree(patchedPages, sizeof(BTLEAdv::PatchedPages));
            if (pageScratch)
                IOFree(pageScratch, PAGE_SIZE);
            if (pagesLock)
                IOLockFree(pagesLock);
            patchedPages = nullptr;
            pageScratch = nullptr;
            pagesLock = nullptr;
        }
        // -btleadvnoapfs skips the APFS hook (#121). The #62 crash after long uptimes can then come back.
        const bool noApfs = checkKernelArgument("-btleadvnoapfs");
        apfsHookWanted = pagesLock && !noApfs;
        {
            int keep = 0;
            keepSymbols = PE_parse_boot_argn("keepsyms", &keep, sizeof(keep)) && keep;
        }
        // Both shared-vnode delivery experiments are withdrawn and unreachable.
        receiverRefineRequested=false;
#if !defined(BTLEADV_SEQUOIA) && !defined(BTLEADV_SONOMA)
        receiverPrivateRequested=traceServicePages&&checkKernelArgument("-btleadvreceiverprivate");
        receiverPrivateTrace=receiverPrivateRequested&&checkKernelArgument("-btleadvprivatetrace");
        receiverIdentityKey=receiverPrivateTrace&&checkKernelArgument("-btleadvreceiveridentity");
        receiverGuardTraceRequested=receiverPrivateTrace&&checkKernelArgument("-btleadvguardtrace");
        traceStartupRead=traceServicePages&&(receiverPrivateRequested||checkKernelArgument("-btleadvprefaulttrace"));
#endif
#if !defined(BTLEADV_SEQUOIA) && !defined(BTLEADV_SONOMA)
        if(receiverRefineRequested&&pagesLock&&publishCall){
            receiverPagesLock=IOLockAlloc();
            receiverPages=static_cast<BTLEAdv::PatchedPages*>(IOMalloc(sizeof(BTLEAdv::PatchedPages)));
            receiverScratch=static_cast<uint8_t*>(IOMalloc(PAGE_SIZE));
            if(receiverPages)memset(receiverPages,0,sizeof(BTLEAdv::PatchedPages));
            const bool resources=receiverPagesLock&&receiverPages&&receiverScratch;
            if(!resources){
                if(receiverPages)IOFree(receiverPages,sizeof(BTLEAdv::PatchedPages));
                if(receiverScratch)IOFree(receiverScratch,PAGE_SIZE);
                if(receiverPagesLock)IOLockFree(receiverPagesLock);
                receiverPages=nullptr;receiverScratch=nullptr;receiverPagesLock=nullptr;
                SYSLOG("btleadv","receiver refinement resources unavailable; it stays off");
            }else thread_call_enter(publishCall);
        }
#endif
        lilu.onPatcherLoadForce([](void *, KernelPatcher &patcher) {
            // Before anything else: the Boot KC's symbols are only sure to be there this early (#121).
            if (apfsHookWanted)
                findApfsVerify();
            KernelPatcher::RouteRequest route("_cs_validate_page", patched_cs_validate_page, orig_cs_validate);
            const bool pageRouted=patcher.routeMultipleLong(KernelPatcher::KernelID, &route, 1);
            __atomic_store_n(&servicePageHookReady,pageRouted?1U:0U,__ATOMIC_RELEASE);
            if (!pageRouted)
                SYSLOG("btleadv", "failed to route cs validation");
            if(traceStartupRead){
                patcher.clearError();
                startupGetBSD=reinterpret_cast<decltype(startupGetBSD)>(patcher.solveSymbol(KernelPatcher::KernelID,"_get_bsdtask_info"));
                startupGetMap=reinterpret_cast<decltype(startupGetMap)>(patcher.solveSymbol(KernelPatcher::KernelID,"_get_task_map"));
                startupMapMin=reinterpret_cast<decltype(startupMapMin)>(patcher.solveSymbol(KernelPatcher::KernelID,"_get_map_min"));
                startupReadMap=reinterpret_cast<decltype(startupReadMap)>(patcher.solveSymbol(KernelPatcher::KernelID,"_vm_map_read_user"));
                if(receiverPrivateRequested){
                    privateWriteMap=reinterpret_cast<decltype(privateWriteMap)>(patcher.solveSymbol(KernelPatcher::KernelID,"_vm_map_write_user"));
                    privateProtectMap=reinterpret_cast<decltype(privateProtectMap)>(patcher.solveSymbol(KernelPatcher::KernelID,"_mach_vm_protect"));
                    privateCheckMap=reinterpret_cast<decltype(privateCheckMap)>(patcher.solveSymbol(KernelPatcher::KernelID,"_vm_map_check_protection"));
                }
                bool routed=false;
                const bool privateReady=!receiverPrivateRequested||(privateWriteMap&&privateProtectMap&&privateCheckMap);
                if(startupGetBSD&&startupGetMap&&startupMapMin&&startupReadMap&&privateReady&&patcher.getError()==KernelPatcher::Error::NoError){
                    KernelPatcher::RouteRequest startupRoute("_task_set_main_thread_qos",patched_startup_qos,orig_startup_qos);
                    routed=patcher.routeMultipleLong(KernelPatcher::KernelID,&startupRoute,1);
                }
                __atomic_store_n(&startupReadHookReady,routed?1U:0U,__ATOMIC_RELEASE);
                refreshReceiverTailActive();
                if(!routed){traceStartupRead=false;SYSLOG("btleadv","startup read observation unavailable");patcher.clearError();}
                thread_call_enter(servicePagePublishCall);
            }
        });
        // Routed on its own: if it fails, bluetoothd is still patched, as before. BTLEAdvVerifyHook: 1 routed,
        // 0 failed, 2 skipped by -btleadvnoapfs, 3 skipped because the address wasn't found early and, without
        // keepsyms=1, a lookup by name now could read freed memory.
        if (noApfs) {
            SYSLOG("btleadv", "-btleadvnoapfs: APFS integrity check hook skipped");
            noteHook("BTLEAdvVerifyHook", 2);
        } else if (apfsHookWanted)
            lilu.onKextLoadForce(&apfsInfo, 1, [](void *, KernelPatcher &patcher, size_t index, mach_vm_address_t address, size_t size) {
                if (index != apfsInfo.loadIndex)
                    return;
                mach_vm_address_t from = apfsVerifyAddress;
                if (from && size && (from < address || from - address >= size))
                    from = 0;   // not inside the APFS that loaded
                if (keepSymbols) {
                    // The symbols stay mapped, so Lilu's own lookup is safe: check the early address against it,
                    // and use it if the early one is missing or differs.
                    const mach_vm_address_t byName = patcher.solveSymbol(index, "_apfs_vnop_verify", address, size);
                    patcher.clearError();
                    if (from)
                        noteHook("BTLEAdvVerifyLookupMatch", byName == from ? 1 : 0);
                    if (byName)
                        from = byName;
                }
                uint32_t state = 3;
                if (from) {
                    patcher.clearError();
                    const mach_vm_address_t routed =
                        patcher.routeFunctionLong(from, reinterpret_cast<mach_vm_address_t>(patched_apfs_verify), true);
                    const bool ok = patcher.getError() == KernelPatcher::Error::NoError && routed && routed != EINVAL;
                    orig_apfs_verify = ok ? routed : 0;
                    state = ok ? 1 : 0;
                    if (!ok) {
                        SYSLOG("btleadv", "failed to route the integrity check");
                        patcher.clearError();
                    }
                } else {
                    SYSLOG("btleadv", "integrity check hook skipped: no early address and no keepsyms=1");
                }
                noteHook("BTLEAdvVerifyHook", state);
                __atomic_store_n(&apfsVerifyReady,state==1,__ATOMIC_RELEASE);
                refreshReceiverTailActive();
                if(receiverRefineActive&&publishCall)thread_call_enter(publishCall);
                if(traceServicePages){
                    KernelPatcher::RouteRequest readRoute("_apfs_vnop_read",patched_apfs_read,orig_apfs_read);
                    const bool readReady=patcher.routeMultipleLong(index,&readRoute,1,address,size);
                    __atomic_store_n(&serviceReadHookReady,readReady?1U:0U,__ATOMIC_RELEASE);
                    if(!readReady){SYSLOG("btleadv","read-only service read observation unavailable");patcher.clearError();}
                    if(servicePagePublishCall)thread_call_enter(servicePagePublishCall);
                }
            });
        hciLock = IOLockAlloc();
        presenceOrderRequested=checkKernelArgument("-btleadvpresenceorder");
        if (hciLock && checkKernelArgument("-btleadvaddrtrace")) {
            addressTraceCall = thread_call_allocate(publishAddressTrace, nullptr);
            traceAddresses = addressTraceCall != nullptr;
            if (!traceAddresses)
                SYSLOG("btleadv", "no memory for address diagnostics, they stay off");
        }
        if (checkKernelArgument("-btleadvreporttrace")||presenceOrderRequested) {
            reportLock=IOSimpleLockAlloc();
            if (reportLock) reportTraceCall=thread_call_allocate(publishReportTrace,nullptr);
            traceReports=reportLock && reportTraceCall;
            if (!traceReports) {
                if (reportLock) {IOSimpleLockFree(reportLock);reportLock=nullptr;}
                SYSLOG("btleadv","no memory for incoming report diagnostics, they stay off");
            }
        }
        traceCommandFlowRequested=checkKernelArgument("-btleadvcommandtrace")||presenceOrderRequested;
        if(traceCommandFlowRequested&&traceReports){commandFlowLock=IOSimpleLockAlloc();traceCommandFlow=commandFlowLock!=nullptr;}
        withdrawalRequested=checkKernelArgument("-btleadvwithdrawprobe");
        withdrawalConfigured=withdrawalRequested&&hciLock&&traceReports&&traceCommandFlow;
        withdrawalProbe.carrierMode=withdrawalConfigured&&checkKernelArgument("-btleadvretirecarrier");
        withdrawalProbe.windowEnabled=withdrawalProbe.carrierMode;
        presenceOrderEnabled=presenceOrderRequested&&hciLock&&traceReports&&traceCommandFlow&&!withdrawalRequested;
        legacyRxRequested=checkKernelArgument("-btleadvlegacyrx");
        legacyRx=legacyRxRequested && traceReports;
        lengthLock = IOSimpleLockAlloc();
        if (!lengthLock)
            SYSLOG("btleadv", "no lock for the data length fix, it stays off");
        lilu.onKextLoadForce(&usbHostInfo, 1, [](void *, KernelPatcher &patcher, size_t index, mach_vm_address_t address, size_t size) {
            if (index != usbHostInfo.loadIndex || !hciLock)
                return;
            KernelPatcher::RouteRequest route(
                "__ZN15IOUSBHostDevice13deviceRequestEP9IOServiceRN11StandardUSB13DeviceRequestEPvP18IOMemoryDescriptorRjP19IOUSBHostCompletionj",
                patched_device_request, orig_device_request);
            const bool routed = patcher.routeMultiple(index, &route, 1, address, size);
            __atomic_store_n(&withdrawalHookReady,routed,__ATOMIC_RELEASE);
            if (!routed) {
                SYSLOG("btleadv", "failed to route device request");
                patcher.clearError();
            }
            noteHook("BTLEAdvHookRouted", routed ? 1 : 0);
            if (orderAsync) noteHook("BTLEAdvOrderEnabled", routed ? 1 : 0);
            // The LE Data Length Change fix also needs the pipe object and its completions.
            KernelPatcher::RouteRequest ioRoute("__ZN13IOUSBHostPipe2ioEP18IOMemoryDescriptorjP19IOUSBHostCompletionj",
                                                patched_pipe_io, orig_pipe_io);
            const bool ioRouted = patcher.routeMultiple(index, &ioRoute, 1, address, size);
            if (!ioRouted) {
                SYSLOG("btleadv", "failed to route pipe io");
                patcher.clearError();
            }
            // 26.5 and later take the configuration descriptor where older builds take the
            // endpoint companion one. Only one of the two exists, so a miss is not an error.
            KernelPatcher::RouteRequest configRoute("__ZN13IOUSBHostPipe28initWithDescriptorsAndOwnersEPKN11StandardUSB18EndpointDescriptorEPKNS0_23ConfigurationDescriptorEP22AppleUSBHostControllerP15IOUSBHostDeviceP18IOUSBHostInterfaceht",
                                                    patched_init_pipe_config, orig_init_pipe_config);
            const bool configRouted = patcher.routeMultiple(index, &configRoute, 1, address, size);
            if (!configRouted)
                patcher.clearError();
            KernelPatcher::RouteRequest initRoute("__ZN13IOUSBHostPipe28initWithDescriptorsAndOwnersEPKN11StandardUSB18EndpointDescriptorEPKNS0_37SuperSpeedEndpointCompanionDescriptorEP22AppleUSBHostControllerP15IOUSBHostDeviceP18IOUSBHostInterfaceht",
                                                  patched_init_pipe, orig_init_pipe);
            const bool initRouted = patcher.routeMultiple(index, &initRoute, 1, address, size);
            if (!initRouted)
                patcher.clearError();
            if (!configRouted && !initRouted)
                SYSLOG("btleadv", "failed to route pipe creation");
            noteHook("BTLEAdvPipeHooks", (configRouted ? 1U : 0U) | (initRouted ? 2U : 0U) | (ioRouted ? 4U : 0U));
            if (traceReports) noteHook("BTLEAdvReportTraceEnabled",ioRouted && (configRouted || initRouted)?1:0);
            if (legacyRxRequested) noteHook("BTLEAdvLegacyRxEnabled",legacyRx && ioRouted && (configRouted || initRouted)?1:0);
        });
    }
};

// Match Xcode's kext lifecycle. The kernel runs C++ initializers; libkmod
// forwards the start/stop callbacks through _realmain and _antimain.
extern "C" {
extern kern_return_t _start(kmod_info_t *, void *);
extern kern_return_t _stop(kmod_info_t *, void *);
extern kern_return_t BTLEAdvFixup_kern_start(kmod_info_t *, void *);
extern kern_return_t BTLEAdvFixup_kern_stop(kmod_info_t *, void *);
__attribute__((visibility("default"))) KMOD_EXPLICIT_DECL(org.forbiddenitlwm.BTLEAdvFixup, xStringify(MODULE_VERSION), _start, _stop)
__attribute__((visibility("hidden"))) kmod_start_func_t *_realmain = BTLEAdvFixup_kern_start;
__attribute__((visibility("hidden"))) kmod_stop_func_t *_antimain = BTLEAdvFixup_kern_stop;
__attribute__((visibility("hidden"))) int _kext_apple_cc = __APPLE_CC__;
}
