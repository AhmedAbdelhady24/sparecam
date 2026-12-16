using Xunit;

namespace SpareCam.Tests;

public class ReconnectPolicyTests
{
    [Theory]
    [InlineData(1, 1000)]
    [InlineData(2, 2000)]
    [InlineData(3, 4000)]
    [InlineData(4, 5000)]
    [InlineData(5, 5000)]
    [InlineData(20, 5000)]
    public void DelayCapsAtFiveSeconds(int attempt, int expectedMs)
    {
        Assert.Equal(expectedMs, ReconnectPolicy.DelayMs(attempt));
    }

    [Fact]
    public void StatusNamesAttempt()
    {
        Assert.Equal("Reconnecting… attempt 3", ReconnectPolicy.StatusText(3));
    }
}
