using Gasp.Audio;
using Gasp.Configuration;
using Gasp.Metadata;
using Gasp.Server;

namespace Gasp.Plugins {
    public interface IGaspHost {
        BroadcastHub Broadcast { get; }
        IMetadataService Metadata { get; }
        IProfileManager ProfileManager { get; }
        SongRequestController SongRequests { get; }
        AudioDuckingMixer AudioMixer { get; }
    }
}
