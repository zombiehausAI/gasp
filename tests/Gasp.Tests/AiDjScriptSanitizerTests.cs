using Gasp.Audio;
using Xunit;

namespace Gasp.Tests {
    public class AiDjScriptSanitizerTests {
        [Fact]
        public void LeakedChainOfThought_IsRejected_SoTheDjFallsBackToATemplate() {
            string leaked = "Thinking Process:\n\n1.  **Analyze the Request:**\n    *   **Role:** Live broadcast radio DJ for station 'Gasp FM'.";
            Assert.Equal("", AiDjBrainService.SanitizeScript(leaked));
        }

        [Fact]
        public void ThinkBlocks_AreStripped_AndTheSpokenLineIsKept() {
            string raw = "<think>The user wants a short intro. Keep it under 25 words.</think>Welcome back to Gasp FM, here is CULT by Magnolia Park.";
            Assert.Equal("Welcome back to Gasp FM, here is CULT by Magnolia Park.", AiDjBrainService.SanitizeScript(raw));
        }

        [Fact]
        public void UnclosedThinkBlock_IsRejected() {
            Assert.Equal("", AiDjBrainService.SanitizeScript("<think>hmm let me think about this"));
        }

        [Fact]
        public void NormalLine_PassesThrough_WithQuotesAndStageCuesRemoved() {
            string raw = "\"Welcome back to Gasp FM. (upbeat music fades) Tonight we're tuned in for 'CULT' by Magnolia Park.\"";
            Assert.Equal("Welcome back to Gasp FM.  Tonight we're tuned in for 'CULT' by Magnolia Park.", AiDjBrainService.SanitizeScript(raw));
        }

        [Fact]
        public void SongTitleStartingWithAnalysisWord_IsNotMistakenForReasoning() {
            // "Let Me Stay Dead" begins with "Let me" but a spoken line wouldn't start that way; a real announcement does.
            Assert.Equal("Up next, Let Me Stay Dead by FKA Rayne.", AiDjBrainService.SanitizeScript("Up next, Let Me Stay Dead by FKA Rayne."));
        }
    }
}
