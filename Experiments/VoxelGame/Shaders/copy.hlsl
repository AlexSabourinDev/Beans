
#include "shared_types.hsh.h"

[[vk::push_constant]] CopyConstants Constants;

[numthreads(64, 1, 1)]
void CS(uint dispatchThreadId : SV_DispatchThreadId)
{
    if (dispatchThreadId * sizeof(uint4) < Constants.Size)
    {
        uint4 data = vk::RawBufferLoad<uint4>(Constants.SourceAddress);
        vk::RawBufferStore(Constants.DestinationAddress, data);
    }
}
