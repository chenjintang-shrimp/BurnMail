#include "pch.h"
#include "Fluent1App.h"
#include "../../Common/ConfigExportWin32Dialog.h"
#include "../Common/WinAppPaths.h"
#include "../Common/WinClipboardHelper.h"
#include "../Common/WinMathPngRenderer.h"

namespace BurnMail::Fluent1 {
namespace {

using namespace winrt;
using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::UI;
using namespace winrt::Windows::UI::Text;
using namespace winrt::Windows::UI::Xaml;
using namespace winrt::Windows::UI::Xaml::Controls;
using namespace winrt::Windows::UI::Xaml::Input;
using namespace winrt::Windows::UI::Xaml::Markup;
using namespace winrt::Windows::UI::Xaml::Media;
using namespace winrt::Windows::UI::Xaml::Media::Animation;
using namespace winrt::Windows::UI::Xaml::Media::Imaging;

constexpr UINT WM_APP_UITASK = WM_APP + 1;

Color HexColor(uint32_t rgb, uint8_t a = 255) {
    return ColorHelper::FromArgb(
        a,
        static_cast<uint8_t>((rgb >> 16) & 0xFF),
        static_cast<uint8_t>((rgb >> 8) & 0xFF),
        static_cast<uint8_t>(rgb & 0xFF)
    );
}

SolidColorBrush MakeBrush(uint32_t rgb, uint8_t a = 255) {
    return SolidColorBrush(HexColor(rgb, a));
}

Style LookupStyle(const wchar_t* key) {
    try {
        auto app = Application::Current();
        if (!app) return nullptr;
        auto obj = app.Resources().TryLookup(box_value(key));
        if (obj) return obj.try_as<Style>();
    } catch (...) {}
    return nullptr;
}

std::wstring Utf8ToW(const char* s) {
    if (!s || s[0] == '\0') return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), len);
    return out;
}

std::string WToUtf8(std::wstring_view w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::string EscapeHtml(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 32);
    for (char c : s) {
        switch (c) {
            case '&':  out += "&amp;"; break;
            case '<':  out += "&lt;"; break;
            case '>':  out += "&gt;"; break;
            case '\n': out += "<br/>"; break;
            case '\r': break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

std::wstring FormatDateShort(int64_t ms) {
    if (ms <= 0) return L"";
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm lt{};
    localtime_s(&lt, &t);
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%02d/%02d %02d:%02d", lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    return buf;
}

std::wstring FormatDateFull(int64_t ms) {
    if (ms <= 0) return L"";
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm lt{};
    localtime_s(&lt, &t);
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%04d-%02d-%02d %02d:%02d",
        lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    return buf;
}

std::wstring InitialsFor(const std::string& name) {
    std::wstring w = Utf8ToW(name.c_str());
    for (wchar_t ch : w) {
        if (ch != L' ' && ch != L'<' && ch != L'"') {
            wchar_t up = (ch >= L'a' && ch <= L'z') ? static_cast<wchar_t>(ch - L'a' + L'A') : ch;
            return std::wstring(1, up);
        }
    }
    return L"B";
}

const wchar_t* GlyphForFolderRole(bm_folder_role_t role) {
    switch (role) {
        case BM_FOLDER_ALL:    return L"\uE715"; // Mail
        case BM_FOLDER_INBOX:  return L"\uE896"; // Download / Inbox
        case BM_FOLDER_SENT:   return L"\uE724"; // Send
        case BM_FOLDER_DRAFTS: return L"\uE70F"; // Edit
        case BM_FOLDER_TRASH:   return L"\uE74D"; // Delete
        case BM_FOLDER_JUNK:    return L"\uE7BA"; // Warning
        case BM_FOLDER_ARCHIVE: return L"\uE7B8"; // Archive
        default:               return L"\uE8B7"; // Folder
    }
}

// Declarative UWP Windows 10 Fluent Design System 1.0 UI tree (Inbox Windows.UI.Xaml):
// Sharp 0px corners, real HostBackdrop Acrylic on Left Nav Pane, real ButtonRevealStyle & ListViewItemRevealStyle!
constexpr wchar_t kMainXamlPart1[] = LR"XAML(
<Grid xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation"
      xmlns:x="http://schemas.microsoft.com/winfx/2006/xaml"
      x:Name="RootGrid"
      Background="Transparent">

  <Grid.ColumnDefinitions>
    <ColumnDefinition x:Name="ColNav" Width="248"/>
    <ColumnDefinition Width="4"/>
    <ColumnDefinition x:Name="ColList" Width="342"/>
    <ColumnDefinition Width="4"/>
    <ColumnDefinition Width="*"/>
  </Grid.ColumnDefinitions>
  <Grid.RowDefinitions>
    <RowDefinition Height="32"/>
    <RowDefinition Height="*"/>
  </Grid.RowDefinitions>

  <!-- LEFT NAVIGATION PANE (spans Row 0..1 so Win10 HostBackdrop Acrylic flows seamlessly to top!) -->
  <Grid x:Name="NavPaneBg" Grid.Column="0" Grid.Row="0" Grid.RowSpan="2">
    <Grid.RowDefinitions>
      <RowDefinition Height="32"/>
      <RowDefinition Height="Auto"/>
      <RowDefinition Height="Auto"/>
      <RowDefinition Height="*"/>
      <RowDefinition Height="Auto"/>
    </Grid.RowDefinitions>

    <!-- Brand header inside top-left titlebar region -->
    <StackPanel Grid.Row="0" Orientation="Horizontal" VerticalAlignment="Center" Margin="12,0,0,0" IsHitTestVisible="False">
      <Viewbox Width="16" Height="16" Margin="0,0,8,0">
        <Canvas Width="256" Height="256">
          <Path Data="M40,112 L128,52 L216,112 Z" Fill="#C21A3E"/>
          <Path Data="M128,52 L216,112 L128,112 Z" Fill="#24000000"/>
          <Rectangle Canvas.Left="36" Canvas.Top="100" Width="184" Height="124" RadiusX="6" RadiusY="6" Fill="#94102E"/>
          <Path Data="M128,196 C84,196 66,160 74,128 C80,104 98,92 102,66 C104,54 102,44 98,34 C124,44 140,66 140,90 C148,82 152,70 150,58 C176,80 190,112 184,144 C178,176 156,196 128,196 Z" Fill="#FF7A1A"/>
          <Path Data="M128,196 C102,196 92,174 98,154 C102,140 114,132 116,114 C132,124 140,138 138,152 C146,148 150,140 150,132 C162,146 164,170 154,184 C148,192 138,196 128,196 Z" Fill="#FFD23F"/>
          <Path Data="M36,130 L128,182 L36,224 Z" Fill="#F45A3C"/>
          <Path Data="M220,130 L128,182 L220,224 Z" Fill="#D63A2E"/>
          <Path Data="M36,224 L128,182 L220,224 Z" Fill="#E84833"/>
        </Canvas>
      </Viewbox>
      <TextBlock x:Name="TitleBrandTb" Text="BurnMail" FontSize="12" FontWeight="Normal" VerticalAlignment="Center"/>
    </StackPanel>

    <!-- Hamburger collapse toggle -->
    <Button x:Name="BtnHamburger" Grid.Row="1"
            Width="48" Height="40"
            HorizontalAlignment="Left"
            Background="Transparent" BorderThickness="1" CornerRadius="0" Padding="0"
            ToolTipService.ToolTip="Toggle navigation">
      <TextBlock x:Name="GlyphHamburger" FontFamily="Segoe MDL2 Assets" Text="&#xE700;" FontSize="15" HorizontalAlignment="Center" VerticalAlignment="Center" RenderTransformOrigin="0.5,0.5">
        <TextBlock.RenderTransform>
          <ScaleTransform/>
        </TextBlock.RenderTransform>
      </TextBlock>
    </Button>

    <!-- + New mail button (Windows 10 Mail iconic style) -->
    <Button x:Name="BtnNewMail" Grid.Row="2"
            Height="44" HorizontalAlignment="Stretch" HorizontalContentAlignment="Left"
            Background="Transparent" BorderThickness="1" CornerRadius="0" Padding="0"
            Margin="0,2,0,6">
      <StackPanel Orientation="Horizontal" VerticalAlignment="Center">
        <TextBlock x:Name="GlyphNewMail" FontFamily="Segoe MDL2 Assets" Text="&#xE710;" FontSize="15" Width="48" TextAlignment="Center" VerticalAlignment="Center"/>
        <TextBlock x:Name="LblNewMail" Text="New mail" FontSize="14" FontWeight="SemiBold" VerticalAlignment="Center" TextWrapping="NoWrap"/>
      </StackPanel>
    </Button>

    <!-- Folder & Account list + Connected Sliding Accent Pill -->
    <ScrollViewer Grid.Row="3" VerticalScrollBarVisibility="Auto">
      <Grid>
        <StackPanel x:Name="NavItemsPanel" Spacing="1">
          <StackPanel.ChildrenTransitions>
            <TransitionCollection>
              <RepositionThemeTransition/>
            </TransitionCollection>
          </StackPanel.ChildrenTransitions>
        </StackPanel>
        <Border x:Name="NavActivePill" Width="3" Height="22"
                HorizontalAlignment="Left" VerticalAlignment="Top"
                IsHitTestVisible="False" Visibility="Collapsed">
          <Border.RenderTransform>
            <CompositeTransform x:Name="NavPillTransform" CenterX="1.5" CenterY="11"/>
          </Border.RenderTransform>
        </Border>
      </Grid>
    </ScrollViewer>

    <!-- Bottom pinned utility buttons -->
    <StackPanel Grid.Row="4" BorderThickness="0,1,0,0" BorderBrush="#1F808080" Padding="0,4,0,6">
      <Button x:Name="BtnThemeQuick" Height="40" HorizontalAlignment="Stretch" HorizontalContentAlignment="Left"
              Background="Transparent" BorderThickness="1" CornerRadius="0" Padding="0">
        <StackPanel Orientation="Horizontal" VerticalAlignment="Center">
          <TextBlock x:Name="GlyphThemeQuick" FontFamily="Segoe MDL2 Assets" Text="&#xE708;" FontSize="15" Width="48" TextAlignment="Center" VerticalAlignment="Center"/>
          <TextBlock x:Name="LblThemeQuick" Text="Dark mode" FontSize="13.5" VerticalAlignment="Center"/>
        </StackPanel>
      </Button>
      <Button x:Name="BtnSettings" Height="40" HorizontalAlignment="Stretch" HorizontalContentAlignment="Left"
              Background="Transparent" BorderThickness="1" CornerRadius="0" Padding="0">
        <StackPanel Orientation="Horizontal" VerticalAlignment="Center">
          <TextBlock FontFamily="Segoe MDL2 Assets" Text="&#xE713;" FontSize="15" Width="48" TextAlignment="Center" VerticalAlignment="Center"/>
          <TextBlock x:Name="LblSettings" Text="Settings" FontSize="13.5" VerticalAlignment="Center"/>
        </StackPanel>
      </Button>
    </StackPanel>
  </Grid>

  <!-- RIGHT TOP TITLEBAR BACKDROP (Col 1..4, Row 0) -->
)XAML";

constexpr wchar_t kMainXamlPart1b[] = LR"XAML(
  <Grid x:Name="TitleRightBg" Grid.Column="1" Grid.ColumnSpan="4" Grid.Row="0"/>

  <!-- FULL-WIDTH TITLEBAR DRAG ZONE + SHARP WIN10 CAPTION BUTTONS -->
  <Grid Grid.Column="0" Grid.ColumnSpan="5" Grid.Row="0">
    <Grid.ColumnDefinitions>
      <ColumnDefinition Width="*"/>
      <ColumnDefinition Width="Auto"/>
    </Grid.ColumnDefinitions>
    <Grid x:Name="TitleDragZone" Grid.Column="0" Background="Transparent"/>
    <StackPanel Grid.Column="1" Orientation="Horizontal">
      <Button x:Name="BtnMin" Width="46" Height="32" Background="Transparent" BorderThickness="0" CornerRadius="0" Padding="0">
        <TextBlock FontFamily="Segoe MDL2 Assets" Text="&#xE921;" FontSize="10" VerticalAlignment="Center" HorizontalAlignment="Center"/>
      </Button>
      <Button x:Name="BtnMax" Width="46" Height="32" Background="Transparent" BorderThickness="0" CornerRadius="0" Padding="0">
        <TextBlock x:Name="MaxGlyphTb" FontFamily="Segoe MDL2 Assets" Text="&#xE922;" FontSize="10" VerticalAlignment="Center" HorizontalAlignment="Center"/>
      </Button>
      <Button x:Name="BtnClose" Width="46" Height="32" Background="Transparent" BorderThickness="0" CornerRadius="0" Padding="0">
        <TextBlock FontFamily="Segoe MDL2 Assets" Text="&#xE8BB;" FontSize="10" VerticalAlignment="Center" HorizontalAlignment="Center"/>
      </Button>
    </StackPanel>
  </Grid>

  <!-- TOP 4px RESIZE STRIP (for frameless top edge resizing) -->
  <Border x:Name="TopResizeStrip" Grid.Column="0" Grid.ColumnSpan="5" Grid.Row="0" Height="4" VerticalAlignment="Top" Background="Transparent"/>

  <!-- SPLITTER 1: Nav | List (opaque surface + crisp 1px Win10 hairline divider, zero transparent black gap) -->
  <Border x:Name="NavSplitter" Grid.Column="1" Grid.Row="1" BorderThickness="1,0,0,0"/>

  <!-- MIDDLE MESSAGE LIST PANE -->
  <Grid x:Name="ListPaneBg" Grid.Column="2" Grid.Row="1">
    <Grid.RowDefinitions>
      <RowDefinition Height="Auto"/>
      <RowDefinition Height="Auto"/>
      <RowDefinition Height="Auto"/>
      <RowDefinition Height="Auto"/>
      <RowDefinition Height="*"/>
    </Grid.RowDefinitions>

    <!-- Folder Title + Left-accessible Sync Button -->
    <Grid Grid.Row="0" Padding="14,10,10,4">
      <Grid.ColumnDefinitions>
        <ColumnDefinition Width="*"/>
        <ColumnDefinition Width="Auto"/>
      </Grid.ColumnDefinitions>
      <StackPanel Grid.Column="0">
        <TextBlock x:Name="FolderTitleTb" Text="All Inboxes" FontSize="20" FontWeight="SemiLight" TextTrimming="CharacterEllipsis"/>
        <TextBlock x:Name="StatusSubTb" Text="Ready" FontSize="11.5" Opacity="0.65" Margin="0,1,0,0"/>
      </StackPanel>
      <Button x:Name="BtnListSync" Grid.Column="1" Width="36" Height="36" VerticalAlignment="Center"
              Background="Transparent" BorderThickness="1" CornerRadius="0" Padding="0"
              ToolTipService.ToolTip="Sync (F5)">
        <TextBlock FontFamily="Segoe MDL2 Assets" Text="&#xE895;" FontSize="14"/>
      </Button>
    </Grid>

    <!-- Windows 10 Mail Filter Pivot (All | Unread | Flagged) -->
    <StackPanel Grid.Row="1" Orientation="Horizontal" Margin="10,2,10,6" Spacing="4">
      <Button x:Name="BtnFilterAll" Background="Transparent" BorderThickness="0" CornerRadius="0" Padding="8,5,8,4">
        <StackPanel>
          <TextBlock Text="All" FontSize="13.5" FontWeight="SemiBold"/>
          <Border x:Name="IndFilterAll" Height="2" Margin="0,4,0,0"/>
        </StackPanel>
      </Button>
      <Button x:Name="BtnFilterUnread" Background="Transparent" BorderThickness="0" CornerRadius="0" Padding="8,5,8,4">
        <StackPanel>
          <TextBlock Text="Unread" FontSize="13.5"/>
          <Border x:Name="IndFilterUnread" Height="2" Margin="0,4,0,0" Visibility="Collapsed"/>
        </StackPanel>
      </Button>
      <Button x:Name="BtnFilterFlagged" Background="Transparent" BorderThickness="0" CornerRadius="0" Padding="8,5,8,4">
        <StackPanel>
          <TextBlock Text="Flagged" FontSize="13.5"/>
          <Border x:Name="IndFilterFlagged" Height="2" Margin="0,4,0,0" Visibility="Collapsed"/>
        </StackPanel>
      </Button>
    </StackPanel>

    <!-- Search Box -->
    <TextBox x:Name="TbSearch" Grid.Row="2" Margin="12,0,12,8" Height="32"
             PlaceholderText="Search mail (Ctrl+F)" CornerRadius="0" FontSize="13"/>

    <!-- Indeterminate UWP ProgressBar -->
    <ProgressBar x:Name="SyncProgress" Grid.Row="3" Height="3" IsIndeterminate="True" Visibility="Collapsed" Margin="0,0,0,2"/>

    <!-- Message ListView with Reveal Highlight -->
    <Grid Grid.Row="4">
      <ListView x:Name="MsgListView" SelectionMode="Single" IsItemClickEnabled="False" Padding="0,0,0,12"/>
      <TextBlock x:Name="EmptyListTb" Text="No messages in this folder" FontSize="13.5" Opacity="0.6"
                 Margin="16,32,16,0" VerticalAlignment="Top" Visibility="Collapsed"/>
    </Grid>
  </Grid>

  <!-- SPLITTER 2: List | Reading -->
)XAML";

constexpr wchar_t kMainXamlPart2[] = LR"XAML(
  <Border x:Name="ListSplitter" Grid.Column="3" Grid.Row="1" BorderThickness="1,0,0,0"/>

  <!-- RIGHT READING / COMPOSE PANE -->
  <Grid x:Name="ReadingPaneBg" Grid.Column="4" Grid.Row="1">
    <Grid.RowDefinitions>
      <RowDefinition Height="44"/>
      <RowDefinition Height="*"/>
    </Grid.RowDefinitions>

    <!-- Left-Aligned Windows 10 Fluent 1.0 Action Bar (minimal cursor distance from message list!) -->
    <Grid x:Name="ActionBar" Grid.Row="0" BorderThickness="0,0,0,1" BorderBrush="#1F808080" Padding="10,0,10,0">
      <Grid.Resources>
        <SolidColorBrush x:Key="ButtonBackgroundDisabled" Color="Transparent"/>
        <SolidColorBrush x:Key="ButtonBorderBrushDisabled" Color="Transparent"/>
        <SolidColorBrush x:Key="ButtonRevealBackgroundDisabled" Color="Transparent"/>
        <SolidColorBrush x:Key="ButtonRevealBorderBrushDisabled" Color="Transparent"/>
      </Grid.Resources>
      <StackPanel Orientation="Horizontal" VerticalAlignment="Center" Spacing="2">
        <Button x:Name="BtnActReply" Height="36" Padding="12,0" Background="Transparent" BorderThickness="1" CornerRadius="0"
                IsEnabled="False">
          <StackPanel Orientation="Horizontal" Spacing="7">
            <TextBlock FontFamily="Segoe MDL2 Assets" Text="&#xE97A;" FontSize="14" VerticalAlignment="Center"/>
            <TextBlock Text="Reply" FontSize="13" VerticalAlignment="Center"/>
          </StackPanel>
        </Button>
        <Button x:Name="BtnActRead" Height="36" Padding="12,0" Background="Transparent" BorderThickness="1" CornerRadius="0"
                IsEnabled="False">
          <StackPanel Orientation="Horizontal" Spacing="7">
            <TextBlock x:Name="GlyphActRead" FontFamily="Segoe MDL2 Assets" Text="&#xE715;" FontSize="14" VerticalAlignment="Center"/>
            <TextBlock x:Name="LblActRead" Text="Mark read" FontSize="13" VerticalAlignment="Center"/>
          </StackPanel>
        </Button>
        <Button x:Name="BtnActFlag" Height="36" Padding="12,0" Background="Transparent" BorderThickness="1" CornerRadius="0"
                IsEnabled="False">
          <StackPanel Orientation="Horizontal" Spacing="7">
            <TextBlock x:Name="GlyphActFlag" FontFamily="Segoe MDL2 Assets" Text="&#xE734;" FontSize="14" VerticalAlignment="Center"/>
            <TextBlock x:Name="LblActFlag" Text="Flag" FontSize="13" VerticalAlignment="Center"/>
          </StackPanel>
        </Button>
        <Button x:Name="BtnActSync" Height="36" Padding="12,0" Background="Transparent" BorderThickness="1" CornerRadius="0">
          <StackPanel Orientation="Horizontal" Spacing="7">
            <TextBlock FontFamily="Segoe MDL2 Assets" Text="&#xE895;" FontSize="14" VerticalAlignment="Center"/>
            <TextBlock Text="Sync" FontSize="13" VerticalAlignment="Center"/>
          </StackPanel>
        </Button>
      </StackPanel>
    </Grid>

    <!-- EMPTY READING STATE -->
    <Grid x:Name="EmptyReadingPanel" Grid.Row="1">
      <StackPanel VerticalAlignment="Center" HorizontalAlignment="Center" Spacing="8" Opacity="0.72">
        <TextBlock FontFamily="Segoe MDL2 Assets" Text="&#xE715;" FontSize="42" HorizontalAlignment="Center" Opacity="0.45"/>
        <TextBlock Text="Select an item to read" FontSize="20" FontWeight="SemiLight" HorizontalAlignment="Center"/>
        <TextBlock Text="Press Ctrl+N to compose  ·  F5 to sync  ·  Settings for Fluent 1.0 theme" FontSize="12.5" Opacity="0.75" HorizontalAlignment="Center" TextAlignment="Center" TextWrapping="Wrap" Margin="24,0"/>
      </StackPanel>
    </Grid>

    <!-- ACTIVE MESSAGE READING VIEW -->
)XAML";

constexpr wchar_t kMainXamlPart2b[] = LR"XAML(
    <Grid x:Name="ReadingContentGrid" Grid.Row="1" Visibility="Collapsed" Padding="24,18,24,16">
      <Grid.RenderTransform>
        <TranslateTransform/>
      </Grid.RenderTransform>
      <Grid.RowDefinitions>
        <RowDefinition Height="Auto"/>
        <RowDefinition Height="Auto"/>
        <RowDefinition Height="Auto"/>
        <RowDefinition Height="Auto"/>
        <RowDefinition Height="*"/>
      </Grid.RowDefinitions>

      <TextBlock x:Name="ReadSubjectTb" Grid.Row="0" FontSize="22" FontWeight="SemiLight" TextWrapping="Wrap" Margin="0,0,0,12"/>

      <Grid Grid.Row="1" Margin="0,0,0,10">
        <Grid.ColumnDefinitions>
          <ColumnDefinition Width="Auto"/>
          <ColumnDefinition Width="*"/>
          <ColumnDefinition Width="Auto"/>
        </Grid.ColumnDefinitions>
        <Border x:Name="ReadAvatarBg" Grid.Column="0" Width="40" Height="40" CornerRadius="20" Margin="0,0,12,0">
          <TextBlock x:Name="ReadAvatarTb" Text="B" FontSize="16" FontWeight="SemiBold" Foreground="White"
                     HorizontalAlignment="Center" VerticalAlignment="Center"/>
        </Border>
        <StackPanel Grid.Column="1" VerticalAlignment="Center">
          <TextBlock x:Name="ReadSenderTb" FontSize="14.5" FontWeight="SemiBold" TextTrimming="CharacterEllipsis"/>
          <TextBlock x:Name="ReadEmailTb" FontSize="12" Opacity="0.68" TextTrimming="CharacterEllipsis"/>
        </StackPanel>
        <TextBlock x:Name="ReadDateTb" Grid.Column="2" FontSize="12" Opacity="0.65" VerticalAlignment="Top" Margin="12,2,0,0"/>
      </Grid>

      <ScrollViewer x:Name="ReadAttBar" Grid.Row="2" Visibility="Collapsed" Margin="0,0,0,10"
                    HorizontalScrollBarVisibility="Auto" VerticalScrollBarVisibility="Disabled">
        <StackPanel x:Name="ReadAttPanel" Orientation="Horizontal" Spacing="6"/>
      </ScrollViewer>

      <!-- Collapsible Inline Quick Reply Card -->
      <Border x:Name="InlineReplyCard" Grid.Row="3" Visibility="Collapsed"
              BorderThickness="1" BorderBrush="#33808080" Padding="14,12" Margin="0,0,0,14" CornerRadius="0">
        <StackPanel Spacing="8">
          <Grid>
            <TextBlock x:Name="InlineReplyLbl" Text="Quick reply (Markdown enabled · Ctrl+Enter to send)" FontSize="12" Opacity="0.75" VerticalAlignment="Center"/>
            <StackPanel Orientation="Horizontal" HorizontalAlignment="Right" Spacing="6">
              <Button x:Name="BtnInlineSend" Content="Send" Height="30" Padding="16,0" Foreground="White" BorderThickness="0" CornerRadius="0"/>
              <Button x:Name="BtnInlineDiscard" Content="Discard" Height="30" Padding="14,0" BorderThickness="1" CornerRadius="0"/>
            </StackPanel>
          </Grid>
          <TextBox x:Name="TbInlineReply" AcceptsReturn="True" TextWrapping="Wrap" Height="92" CornerRadius="0"
                   PlaceholderText="Write your reply in Markdown..."/>
        </StackPanel>
      </Border>

      <!-- Direct2D litehtml Rendered Body -->
      <Border Grid.Row="4" BorderThickness="1" BorderBrush="#1F808080" Background="White">
        <ScrollViewer x:Name="BodyScroller" VerticalScrollBarVisibility="Auto" HorizontalScrollBarVisibility="Auto">
          <Grid HorizontalAlignment="Left" VerticalAlignment="Top" Margin="14,12,14,16" Background="Transparent">
            <Image x:Name="BodyImage" Stretch="None" HorizontalAlignment="Left" VerticalAlignment="Top"/>
            <Canvas x:Name="BodySelectionCanvas" IsHitTestVisible="False" HorizontalAlignment="Left" VerticalAlignment="Top"/>
          </Grid>
        </ScrollViewer>
      </Border>
    </Grid>

    <!-- FULL COMPOSE VIEW -->
    <Grid x:Name="ComposeGrid" Grid.Row="0" Grid.RowSpan="2" Visibility="Collapsed">
      <Grid.RowDefinitions>
        <RowDefinition Height="44"/>
        <RowDefinition Height="Auto"/>
        <RowDefinition Height="Auto"/>
        <RowDefinition Height="Auto"/>
        <RowDefinition Height="Auto"/>
        <RowDefinition Height="*"/>
      </Grid.RowDefinitions>

      <Grid Grid.Row="0" BorderThickness="0,0,0,1" BorderBrush="#1F808080" Padding="14,0">
        <StackPanel Orientation="Horizontal" VerticalAlignment="Center" Spacing="6">
          <Button x:Name="BtnCompSend" Content="Send" Height="32" Padding="18,0" Foreground="White" BorderThickness="0" CornerRadius="0"/>
          <Button x:Name="BtnCompSaveDraft" Content="Save Draft" Height="32" Padding="14,0" Background="Transparent" BorderThickness="1" CornerRadius="0"/>
          <Button x:Name="BtnCompDiscard" Content="Discard" Height="32" Padding="14,0" Background="Transparent" BorderThickness="1" CornerRadius="0"/>
          <Button x:Name="BtnCompAttach" Content="Attach" Height="32" Padding="14,0" Background="Transparent" BorderThickness="1" CornerRadius="0"/>
          <Button x:Name="BtnCompMd" Content="Markdown: On" Height="32" Padding="12,0" Background="Transparent" BorderThickness="1" CornerRadius="0"/>
          <Button x:Name="BtnCompWrite" Content="Write" Height="32" Padding="12,0" Background="Transparent" BorderThickness="1" CornerRadius="0"/>
          <Button x:Name="BtnCompPreview" Content="Preview" Height="32" Padding="12,0" Background="Transparent" BorderThickness="1" CornerRadius="0"/>
        </StackPanel>
      </Grid>

      <Grid Grid.Row="1" Padding="20,10,20,6">
        <Grid.ColumnDefinitions>
          <ColumnDefinition Width="64"/>
          <ColumnDefinition Width="*"/>
        </Grid.ColumnDefinitions>
        <TextBlock Text="From" VerticalAlignment="Center" Opacity="0.7" FontSize="13"/>
        <ComboBox x:Name="CbCompFrom" Grid.Column="1" HorizontalAlignment="Stretch" CornerRadius="0"/>
      </Grid>

      <Grid Grid.Row="2" Padding="20,4,20,6">
        <Grid.ColumnDefinitions>
          <ColumnDefinition Width="64"/>
          <ColumnDefinition Width="*"/>
        </Grid.ColumnDefinitions>
        <TextBlock Text="To" VerticalAlignment="Center" Opacity="0.7" FontSize="13"/>
        <TextBox x:Name="TbCompTo" Grid.Column="1" PlaceholderText="recipient@example.com" CornerRadius="0"/>
      </Grid>

      <TextBox x:Name="TbCompSubj" Grid.Row="3" Margin="20,4,20,8" PlaceholderText="Add a subject"
               FontSize="17" FontWeight="SemiLight" CornerRadius="0"/>

      <ScrollViewer x:Name="CompAttBar" Grid.Row="4" Visibility="Collapsed" Margin="20,0,20,8"
                    HorizontalScrollBarVisibility="Auto" VerticalScrollBarVisibility="Disabled">
        <StackPanel x:Name="CompAttPanel" Orientation="Horizontal" Spacing="6"/>
      </ScrollViewer>

      <Grid Grid.Row="5" Margin="20,0,20,16">
        <TextBox x:Name="TbCompBody" AcceptsReturn="True" TextWrapping="Wrap" VerticalAlignment="Stretch"
                 PlaceholderText="Write your message (GFM Markdown &amp; LaTeX supported · Ctrl+Enter to send)"
                 FontSize="14" CornerRadius="0" ScrollViewer.VerticalScrollBarVisibility="Auto"/>
        <Border x:Name="PreviewBorder" Visibility="Collapsed" BorderThickness="1" BorderBrush="#26808080" Background="White">
          <ScrollViewer x:Name="PreviewScroller" VerticalScrollBarVisibility="Auto" HorizontalScrollBarVisibility="Auto">
            <Image x:Name="PreviewImage" Stretch="None" HorizontalAlignment="Left" VerticalAlignment="Top" Margin="14,12,14,16"/>
          </ScrollViewer>
        </Border>
      </Grid>
    </Grid>
  </Grid>

  <!-- SLIDE-IN WINDOWS 10 SETTINGS & ACCOUNTS PANE -->
)XAML";

constexpr wchar_t kMainXamlPart3[] = LR"XAML(
  <Grid x:Name="SettingsOverlay" Grid.Column="0" Grid.ColumnSpan="5" Grid.Row="1" Visibility="Collapsed">
    <Border x:Name="SettingsBackdrop" Background="#48000000"/>
    <Grid x:Name="SettingsDrawer" Width="348" HorizontalAlignment="Right" BorderThickness="1,0,0,0" BorderBrush="#2A808080">
      <Grid.RenderTransform>
        <TranslateTransform x:Name="SettingsTransform" X="348"/>
      </Grid.RenderTransform>
      <Grid.RowDefinitions>
        <RowDefinition Height="48"/>
        <RowDefinition Height="*"/>
      </Grid.RowDefinitions>

      <Grid Grid.Row="0" Padding="18,0,10,0" BorderThickness="0,0,0,1" BorderBrush="#1F808080">
        <TextBlock Text="Settings" FontSize="18" FontWeight="SemiLight" VerticalAlignment="Center"/>
        <Button x:Name="BtnSettingsClose" Width="36" Height="36" HorizontalAlignment="Right"
                Background="Transparent" BorderThickness="0" CornerRadius="0">
          <TextBlock FontFamily="Segoe MDL2 Assets" Text="&#xE8BB;" FontSize="12"/>
        </Button>
      </Grid>

      <ScrollViewer Grid.Row="1" VerticalScrollBarVisibility="Auto" Padding="18,14,18,24">
        <StackPanel Spacing="18">
          <!-- Personalization -->
          <StackPanel Spacing="10">
            <TextBlock Text="Personalization" FontSize="14.5" FontWeight="SemiBold"/>
            <ToggleSwitch x:Name="TsDarkMode" Header="App Theme" OnContent="Dark" OffContent="Light"/>
            <ToggleSwitch x:Name="TsAcrylic" Header="Fluent 1.0 Acrylic Pane" OnContent="On" OffContent="Off" IsOn="True"/>
            <TextBlock Text="Accent Color" FontSize="13" Margin="0,4,0,0"/>
            <StackPanel x:Name="AccentSwatchesPanel" Orientation="Horizontal" Spacing="8"/>
            <TextBlock Text="Auto-Refresh Inbox" FontSize="13" Margin="0,6,0,0"/>
            <ComboBox x:Name="CbAutoRefresh" HorizontalAlignment="Stretch" CornerRadius="0"/>
            <TextBlock Text="Interface Style (Restart &amp; Remember)" FontSize="13" Margin="0,6,0,0"/>
            <Grid>
              <Grid.ColumnDefinitions>
                <ColumnDefinition Width="*"/>
                <ColumnDefinition Width="Auto"/>
              </Grid.ColumnDefinitions>
              <ComboBox x:Name="CbUiEra" Grid.Column="0" HorizontalAlignment="Stretch" CornerRadius="0"/>
              <Button x:Name="BtnUiSwitch" Grid.Column="1" Content="Switch" Height="32" Padding="14,0"
                      Margin="8,0,0,0" Foreground="White" BorderThickness="0" CornerRadius="0"/>
            </Grid>
          </StackPanel>

          <Border Height="1" Background="#1F808080"/>

          <!-- Manage Accounts -->
          <StackPanel Spacing="10">
            <Grid>
              <TextBlock Text="Manage Accounts" FontSize="14.5" FontWeight="SemiBold" VerticalAlignment="Center"/>
              <Button x:Name="BtnAccAddToggle" Content="+ Add Account" HorizontalAlignment="Right" Height="30" Padding="12,0"
                      Foreground="White" BorderThickness="0" CornerRadius="0"/>
            </Grid>

            <Button x:Name="BtnAccMsOAuth" Content="Sign in with Microsoft (Outlook)" HorizontalAlignment="Stretch"
                    Height="34" Padding="14,0" Foreground="White" BorderThickness="0" CornerRadius="0"/>

            <Button x:Name="BtnExportQr" Content="Export Config QR (burnmail://)" HorizontalAlignment="Stretch"
                    Height="32" Padding="14,0" CornerRadius="0"/>

            <StackPanel x:Name="AccListPanel" Spacing="8"/>

            <StackPanel x:Name="AccAddForm" Spacing="8" Visibility="Collapsed">
              <TextBox x:Name="TbAccEmail" Header="Email address" PlaceholderText="you@example.com" CornerRadius="0"/>
              <PasswordBox x:Name="PbAccPass" Header="Password / App password" PlaceholderText="App password" CornerRadius="0"/>
              <TextBox x:Name="TbAccImap" Header="IMAP server (port 993)" PlaceholderText="imap.example.com" CornerRadius="0"/>
              <TextBox x:Name="TbAccSmtp" Header="SMTP server (port 465)" PlaceholderText="smtp.example.com" CornerRadius="0"/>
              <ToggleSwitch x:Name="TsAccDirect" Header="Proxy" OnContent="Direct (bypass system proxy)" OffContent="Use system proxy"/>
              <Button x:Name="BtnAccSave" Content="Save &amp; Connect" Height="34" Padding="18,0"
                      Foreground="White" BorderThickness="0" CornerRadius="0" Margin="0,4,0,0"/>
            </StackPanel>
          </StackPanel>
        </StackPanel>
      </ScrollViewer>
    </Grid>
  </Grid>

  <!-- IN-APP FLUENT 1.0 TOAST BANNER -->
  <Border x:Name="ToastCard" Grid.Column="0" Grid.ColumnSpan="5" Grid.Row="1"
          HorizontalAlignment="Right" VerticalAlignment="Bottom"
          Margin="0,0,20,20" Width="320" Visibility="Collapsed"
          BorderThickness="1" BorderBrush="#33808080" CornerRadius="0">
    <Grid>
      <Grid.ColumnDefinitions>
        <ColumnDefinition Width="4"/>
        <ColumnDefinition Width="*"/>
      </Grid.ColumnDefinitions>
      <Border x:Name="ToastAccentBar" Grid.Column="0"/>
      <StackPanel Grid.Column="1" Padding="12,10,12,10" Spacing="2">
        <TextBlock x:Name="ToastTitleTb" FontSize="13" FontWeight="SemiBold" TextTrimming="CharacterEllipsis"/>
        <TextBlock x:Name="ToastBodyTb" FontSize="12" Opacity="0.78" TextWrapping="Wrap" MaxLines="2"/>
      </StackPanel>
    </Grid>
  </Border>
</Grid>
)XAML";

} // namespace

Fluent1App::Fluent1App() = default;

Fluent1App::~Fluent1App() {
    alive_->store(false, std::memory_order_release);
    if (nav_animating_) {
        CompositionTarget::Rendering(nav_render_token_);
        nav_animating_ = false;
    }
    idle_watch_.StopAll();
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }
    if (toast_timer_) {
        toast_timer_.Stop();
        toast_timer_ = nullptr;
    }
    if (auto_refresh_timer_) {
        auto_refresh_timer_.Stop();
        auto_refresh_timer_ = nullptr;
    }
    xaml_native2_ = nullptr;
    if (xaml_source_) {
        xaml_source_.Close();
        xaml_source_ = nullptr;
    }
    if (xaml_manager_) {
        xaml_manager_.Close();
        xaml_manager_ = nullptr;
    }
}

bool Fluent1App::Initialize(HINSTANCE hinst, int show_cmd) {
    hinst_ = hinst;
    LoadSettingsFromRegistry();

    // Initialize UWP XAML Islands manager on STA thread
    xaml_manager_ = Hosting::WindowsXamlManager::InitializeForCurrentThread();

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &Fluent1App::StaticWndProc;
    wc.hInstance     = hinst_;
    wc.hIcon         = static_cast<HICON>(LoadImageW(hinst_, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    wc.hIconSm       = static_cast<HICON>(LoadImageW(hinst_, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wc.lpszClassName = L"BurnMailFluent1WindowClass";
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        wc.lpszClassName,
        L"BurnMail",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, 1280, 820,
        nullptr, nullptr, hinst_, this
    );
    if (!hwnd_) return false;

    UpdateDpiScale();

    // Authentic Windows 10 0px sharp corners even on Windows 11!
    DWORD corner_pref = 1; // DWMWCP_DONOTROUND
    DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner_pref, sizeof(corner_pref));

    // Keep native DWM drop shadow on frameless-top window
    MARGINS shadow_margin{ 0, 0, 0, 1 };
    DwmExtendFrameIntoClientArea(hwnd_, &shadow_margin);

    int init_w = static_cast<int>(std::round(1280.0f * dpi_scale_));
    int init_h = static_cast<int>(std::round(820.0f * dpi_scale_));
    SetWindowPos(hwnd_, nullptr, 0, 0, init_w, init_h, SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED);

    // Attach DesktopWindowXamlSource to Win32 HWND
    xaml_source_ = Hosting::DesktopWindowXamlSource();
    auto interop = xaml_source_.as<IDesktopWindowXamlSourceNative>();
    if (FAILED(interop->AttachToWindow(hwnd_))) return false;
    interop->get_WindowHandle(&xaml_hwnd_);
    xaml_native2_ = xaml_source_.as<IDesktopWindowXamlSourceNative2>();

    if (!BuildXamlTree()) return false;
    WireEvents();
    ApplyThemeAndAccent();
    ResizeXamlIsland();

    // Load shared accounts from Windows Credential Manager
    accounts_ = LoadAccountsFromVault();
    bool direct = !accounts_.empty() && accounts_.front().direct_proxy;
    EnsureClientOpen(direct);
    for (const auto& acc : accounts_) RegisterAccountInCore(acc);
    RebuildNavList();

    ShowWindow(hwnd_, show_cmd);
    UpdateWindow(hwnd_);
    UpdateMaximizeGlyph();

    tray_.Initialize(
        hwnd_, hinst_, 101,
        L"LinCube.BurnMail.Fluent1", L"BurnMail (Fluent 1)",
        {
            [this]() { PostUiTask([this]() { tray_.RestoreFromTray(); }); },
            [this]() { PostUiTask([this]() { SyncCurrentViewAsync(); }); },
            [this]() { PostUiTask([this]() { really_quit_ = true; DestroyWindow(hwnd_); }); }
        }
    );

    if (!accounts_.empty()) {
        status_sub_tb_.Text(L"Connecting...");
        for (const auto& acc : accounts_) {
            RefreshAccountFoldersAsync(acc.account_id, false);
            RefreshAccountFoldersAsync(acc.account_id, true);
        }
        RefreshMessageList();
        if (messages_.empty()) SyncCurrentViewAsync();
    } else {
        ShowToast(L"Welcome to BurnMail", L"Open Settings in the bottom-left to add your mail account.");
    }
    return true;
}

int Fluent1App::Run() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN) {
            bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if ((ctrl && (msg.wParam == 'N' || msg.wParam == 'F' || msg.wParam == 'R' || msg.wParam == 'Q' || msg.wParam == VK_RETURN))
                || msg.wParam == VK_F5 || msg.wParam == VK_ESCAPE) {
                OnKeyAccelerator(msg.wParam);
                continue;
            }
        }
        BOOL xaml_processed = FALSE;
        if (xaml_native2_) {
            xaml_native2_->PreTranslateMessage(&msg, &xaml_processed);
        }
        if (!xaml_processed) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK Fluent1App::StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Fluent1App* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        app = static_cast<Fluent1App*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
        app->hwnd_ = hwnd;
    } else {
        app = reinterpret_cast<Fluent1App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return app ? app->HandleMessage(msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Fluent1App::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp == TRUE) {
                auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lp);
                LONG orig_top = params->rgrc[0].top;
                DefWindowProcW(hwnd_, msg, wp, lp);
                if (IsZoomed(hwnd_)) {
                    UINT dpi = static_cast<UINT>(std::round(dpi_scale_ * 96.0f));
                    int cy = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
                    params->rgrc[0].top = orig_top + cy;
                } else {
                    params->rgrc[0].top = orig_top;
                }
                return 0;
            }
            break;

        case WM_SIZE:
            ResizeXamlIsland();
            UpdateMaximizeGlyph();
            if (has_active_msg_ && !compose_open_) {
                RenderActiveBody();
            } else if (compose_open_ && compose_preview_) {
                UpdateComposePreview();
            }
            return 0;

        case WM_DPICHANGED:
            UpdateDpiScale();
            if (auto* sug = reinterpret_cast<RECT*>(lp)) {
                SetWindowPos(hwnd_, nullptr, sug->left, sug->top,
                    sug->right - sug->left, sug->bottom - sug->top, SWP_NOZORDER | SWP_NOACTIVATE);
            }
            ResizeXamlIsland();
            if (has_active_msg_ && !compose_open_) RenderActiveBody();
            return 0;

        case WM_SETFOCUS:
            if (xaml_hwnd_) SetFocus(xaml_hwnd_);
            return 0;

        case WM_APP_UITASK:
            DrainUiTasks();
            return 0;

        case WM_CLOSE:
            if (!really_quit_) {
                tray_.HideToTray();
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            tray_.Shutdown();
            SaveSettingsToRegistry();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

void Fluent1App::UpdateDpiScale() {
    UINT dpi = 96;
    if (hwnd_) dpi = GetDpiForWindow(hwnd_);
    dpi_scale_ = std::max(1.0f, static_cast<float>(dpi) / 96.0f);
}

void Fluent1App::ResizeXamlIsland() {
    if (!hwnd_ || !xaml_hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    SetWindowPos(xaml_hwnd_, nullptr, 0, 0,
        std::max<LONG>(1, rc.right - rc.left),
        std::max<LONG>(1, rc.bottom - rc.top),
        SWP_SHOWWINDOW | SWP_NOACTIVATE);
}

void Fluent1App::UpdateMaximizeGlyph() {
    if (!max_glyph_tb_ || !hwnd_) return;
    max_glyph_tb_.Text(IsZoomed(hwnd_) ? L"\uE923" : L"\uE922");
}

bool Fluent1App::BuildXamlTree() {
    std::wstring xaml_str;
    xaml_str.reserve(24000);
    xaml_str += kMainXamlPart1;
    xaml_str += kMainXamlPart1b;
    xaml_str += kMainXamlPart2;
    xaml_str += kMainXamlPart2b;
    xaml_str += kMainXamlPart3;
    auto obj = XamlReader::Load(xaml_str);
    root_grid_ = obj.try_as<Grid>();
    if (!root_grid_) return false;
    xaml_source_.Content(root_grid_);

    auto find = [&](const wchar_t* name) { return root_grid_.FindName(name); };

    col_nav_              = find(L"ColNav").as<ColumnDefinition>();
    col_list_             = find(L"ColList").as<ColumnDefinition>();
    nav_pane_bg_          = find(L"NavPaneBg").as<Grid>();
    list_pane_bg_         = find(L"ListPaneBg").as<Grid>();
    reading_pane_bg_      = find(L"ReadingPaneBg").as<Grid>();
    title_drag_zone_      = find(L"TitleDragZone").as<Grid>();
    top_resize_strip_     = find(L"TopResizeStrip").as<Border>();
    title_brand_tb_       = find(L"TitleBrandTb").as<TextBlock>();
    btn_min_              = find(L"BtnMin").as<Button>();
    btn_max_              = find(L"BtnMax").as<Button>();
    btn_close_            = find(L"BtnClose").as<Button>();
    max_glyph_tb_         = find(L"MaxGlyphTb").as<TextBlock>();

    btn_hamburger_        = find(L"BtnHamburger").as<Button>();
    glyph_hamburger_      = find(L"GlyphHamburger").as<TextBlock>();
    btn_new_mail_         = find(L"BtnNewMail").as<Button>();
    lbl_new_mail_         = find(L"LblNewMail").as<TextBlock>();
    nav_items_panel_      = find(L"NavItemsPanel").as<StackPanel>();
    nav_active_pill_      = find(L"NavActivePill").as<Border>();
    nav_pill_transform_   = find(L"NavPillTransform").as<CompositeTransform>();
    btn_theme_quick_      = find(L"BtnThemeQuick").as<Button>();
    glyph_theme_quick_    = find(L"GlyphThemeQuick").as<TextBlock>();
    lbl_theme_quick_      = find(L"LblThemeQuick").as<TextBlock>();
    btn_settings_         = find(L"BtnSettings").as<Button>();
    lbl_settings_         = find(L"LblSettings").as<TextBlock>();

    nav_splitter_         = find(L"NavSplitter").as<Border>();
    list_splitter_        = find(L"ListSplitter").as<Border>();

    folder_title_tb_      = find(L"FolderTitleTb").as<TextBlock>();
    status_sub_tb_        = find(L"StatusSubTb").as<TextBlock>();
    btn_list_sync_        = find(L"BtnListSync").as<Button>();
    btn_filter_all_       = find(L"BtnFilterAll").as<Button>();
    btn_filter_unread_    = find(L"BtnFilterUnread").as<Button>();
    btn_filter_flagged_   = find(L"BtnFilterFlagged").as<Button>();
    ind_filter_all_       = find(L"IndFilterAll").as<Border>();
    ind_filter_unread_    = find(L"IndFilterUnread").as<Border>();
    ind_filter_flagged_   = find(L"IndFilterFlagged").as<Border>();
    tb_search_            = find(L"TbSearch").as<TextBox>();
    sync_progress_        = find(L"SyncProgress").as<ProgressBar>();
    msg_list_view_        = find(L"MsgListView").as<ListView>();
    empty_list_tb_        = find(L"EmptyListTb").as<TextBlock>();

    action_bar_           = find(L"ActionBar").as<Grid>();
    btn_act_reply_        = find(L"BtnActReply").as<Button>();
    btn_act_read_         = find(L"BtnActRead").as<Button>();
    glyph_act_read_       = find(L"GlyphActRead").as<TextBlock>();
    lbl_act_read_         = find(L"LblActRead").as<TextBlock>();
    btn_act_flag_         = find(L"BtnActFlag").as<Button>();
    glyph_act_flag_       = find(L"GlyphActFlag").as<TextBlock>();
    lbl_act_flag_         = find(L"LblActFlag").as<TextBlock>();
    btn_act_sync_         = find(L"BtnActSync").as<Button>();

    empty_reading_panel_  = find(L"EmptyReadingPanel").as<Grid>();
    reading_content_grid_ = find(L"ReadingContentGrid").as<Grid>();
    read_subject_tb_      = find(L"ReadSubjectTb").as<TextBlock>();
    read_avatar_bg_       = find(L"ReadAvatarBg").as<Border>();
    read_avatar_tb_       = find(L"ReadAvatarTb").as<TextBlock>();
    read_sender_tb_       = find(L"ReadSenderTb").as<TextBlock>();
    read_email_tb_        = find(L"ReadEmailTb").as<TextBlock>();
    read_date_tb_         = find(L"ReadDateTb").as<TextBlock>();
    read_att_bar_         = find(L"ReadAttBar").as<ScrollViewer>();
    read_att_panel_       = find(L"ReadAttPanel").as<StackPanel>();
    inline_reply_card_    = find(L"InlineReplyCard").as<Border>();
    inline_reply_lbl_     = find(L"InlineReplyLbl").as<TextBlock>();
    tb_inline_reply_      = find(L"TbInlineReply").as<TextBox>();
    btn_inline_send_      = find(L"BtnInlineSend").as<Button>();
    btn_inline_discard_   = find(L"BtnInlineDiscard").as<Button>();
    body_scroller_        = find(L"BodyScroller").as<ScrollViewer>();
    body_image_           = find(L"BodyImage").as<Image>();
    body_selection_canvas_= find(L"BodySelectionCanvas").as<Canvas>();

    compose_grid_         = find(L"ComposeGrid").as<Grid>();
    btn_comp_send_        = find(L"BtnCompSend").as<Button>();
    btn_comp_save_draft_  = find(L"BtnCompSaveDraft").as<Button>();
    btn_comp_discard_     = find(L"BtnCompDiscard").as<Button>();
    btn_comp_attach_      = find(L"BtnCompAttach").as<Button>();
    btn_comp_md_          = find(L"BtnCompMd").as<Button>();
    btn_comp_write_       = find(L"BtnCompWrite").as<Button>();
    btn_comp_preview_     = find(L"BtnCompPreview").as<Button>();
    cb_comp_from_         = find(L"CbCompFrom").as<ComboBox>();
    tb_comp_to_           = find(L"TbCompTo").as<TextBox>();
    tb_comp_subj_         = find(L"TbCompSubj").as<TextBox>();
    comp_att_bar_         = find(L"CompAttBar").as<ScrollViewer>();
    comp_att_panel_       = find(L"CompAttPanel").as<StackPanel>();
    tb_comp_body_         = find(L"TbCompBody").as<TextBox>();
    preview_scroller_     = find(L"PreviewScroller").as<ScrollViewer>();
    preview_image_        = find(L"PreviewImage").as<Image>();

    settings_overlay_     = find(L"SettingsOverlay").as<Grid>();
    settings_backdrop_    = find(L"SettingsBackdrop").as<Border>();
    settings_drawer_      = find(L"SettingsDrawer").as<Grid>();
    settings_transform_   = find(L"SettingsTransform").as<TranslateTransform>();
    btn_settings_close_   = find(L"BtnSettingsClose").as<Button>();
    ts_dark_mode_         = find(L"TsDarkMode").as<ToggleSwitch>();
    ts_acrylic_           = find(L"TsAcrylic").as<ToggleSwitch>();
    accent_swatches_panel_= find(L"AccentSwatchesPanel").as<StackPanel>();
    cb_ui_era_            = find(L"CbUiEra").as<ComboBox>();
    btn_ui_switch_        = find(L"BtnUiSwitch").as<Button>();
    cb_auto_refresh_      = find(L"CbAutoRefresh").as<ComboBox>();
    btn_acc_ms_oauth_     = find(L"BtnAccMsOAuth").as<Button>();
    btn_export_qr_        = find(L"BtnExportQr").as<Button>();
    btn_acc_add_toggle_   = find(L"BtnAccAddToggle").as<Button>();
    acc_list_panel_       = find(L"AccListPanel").as<StackPanel>();
    acc_add_form_         = find(L"AccAddForm").as<StackPanel>();
    tb_acc_email_         = find(L"TbAccEmail").as<TextBox>();
    pb_acc_pass_          = find(L"PbAccPass").as<PasswordBox>();
    tb_acc_imap_          = find(L"TbAccImap").as<TextBox>();
    tb_acc_smtp_          = find(L"TbAccSmtp").as<TextBox>();
    ts_acc_direct_        = find(L"TsAccDirect").as<ToggleSwitch>();
    btn_acc_save_         = find(L"BtnAccSave").as<Button>();

    toast_card_           = find(L"ToastCard").as<Border>();
    toast_accent_bar_     = find(L"ToastAccentBar").as<Border>();
    toast_title_tb_       = find(L"ToastTitleTb").as<TextBlock>();
    toast_body_tb_        = find(L"ToastBodyTb").as<TextBlock>();

    // Apply native Windows 10 Fluent 1.0 Reveal Highlight style safely after XamlReader::Load
    if (auto reveal = LookupStyle(L"ButtonRevealStyle")) {
        for (Button const& b : { btn_hamburger_, btn_new_mail_, btn_theme_quick_, btn_settings_,
                                 btn_min_, btn_max_, btn_list_sync_,
                                 btn_filter_all_, btn_filter_unread_, btn_filter_flagged_,
                                 btn_act_reply_, btn_act_read_, btn_act_flag_, btn_act_sync_,
                                 btn_inline_discard_, btn_comp_save_draft_, btn_comp_discard_, btn_comp_attach_, btn_comp_md_,
                                 btn_comp_write_, btn_comp_preview_, btn_settings_close_ }) {
            if (b) b.Style(reveal);
        }
    }

    // Restore column widths
    col_nav_.Width(GridLength{ nav_collapsed_ ? 48.0 : nav_width_, GridUnitType::Pixel });
    col_list_.Width(GridLength{ list_width_, GridUnitType::Pixel });

    // Build 6 Windows 10 accent color swatches inside Settings
    for (int i = 0; i < kAccentCount; ++i) {
        Button sw;
        sw.Width(36);
        sw.Height(36);
        sw.CornerRadius(CornerRadius{ 0, 0, 0, 0 });
        sw.Padding(Thickness{ 0, 0, 0, 0 });
        sw.Background(MakeBrush(kAccents[i].rgb));
        sw.BorderThickness(Thickness{ 2, 2, 2, 2 });
        ToolTipService::SetToolTip(sw, box_value(kAccents[i].name));
        sw.Click([this, i](auto const&, auto const&) {
            accent_idx_ = i;
            ApplyThemeAndAccent();
            RebuildNavList();
            RefreshMessageList();
            SaveSettingsToRegistry();
        });
        accent_swatches_panel_.Children().Append(sw);
    }

    // Populate Windows Interface Era Switcher
    for (int i = 0; i < BurnMail::Windows::kUiEraCount; ++i) {
        cb_ui_era_.Items().Append(box_value(BurnMail::Windows::UiEraDisplayName(static_cast<BurnMail::Windows::UiEra>(i))));
    }
    cb_ui_era_.SelectedIndex(static_cast<int>(BurnMail::Windows::LoadPreferredEra()));

    // Populate Auto-Refresh Inbox Presets (default 15 min)
    for (int m : BurnMail::UiCommon::kAutoRefreshPresets) {
        cb_auto_refresh_.Items().Append(box_value(BurnMail::UiCommon::FormatAutoRefreshLabelW(m)));
    }
    auto_refresh_minutes_ = BurnMail::UiCommon::LoadAutoRefreshMinutes();
    cb_auto_refresh_.SelectedIndex(BurnMail::UiCommon::AutoRefreshPresetIndex(auto_refresh_minutes_));

    auto_refresh_timer_ = DispatcherTimer();
    auto_refresh_timer_.Tick([this](auto const&, auto const&) {
        if (!syncing_ && client_ && !accounts_.empty()) {
            SyncCurrentViewAsync();
        }
    });
    ConfigureAutoRefreshTimer(auto_refresh_minutes_, false);

    html_renderer_.SetOnImageReady([this, alive = alive_]() {
        if (!alive->load(std::memory_order_acquire)) return;
        PostUiTask([this, alive]() {
            if (!alive->load(std::memory_order_acquire) || !has_active_msg_ || compose_open_) return;
            RenderActiveBody();
        });
    });

    toast_timer_ = DispatcherTimer();
    toast_timer_.Interval(std::chrono::milliseconds(3200));
    toast_timer_.Tick([this](auto const&, auto const&) {
        toast_timer_.Stop();
        toast_card_.Visibility(Visibility::Collapsed);
    });

    return true;
}

void Fluent1App::WireEvents() {
    // Seamless Windows 10 titlebar dragging, Aero Snap, double-click maximize & right-click system menu
    // Uses physical screen coordinates (GetCursorPos + SetWindowPos) because XAML Island InputSite uses
    // WM_POINTER and ignores synchronous WM_NCLBUTTONDOWN(HTCAPTION) on Windows 10/11.
    title_drag_zone_.PointerPressed([this](auto const&, PointerRoutedEventArgs const& e) {
        auto props = e.GetCurrentPoint(title_drag_zone_).Properties();
        if (props.IsRightButtonPressed()) {
            POINT pt{};
            GetCursorPos(&pt);
            if (HMENU sys = GetSystemMenu(hwnd_, FALSE)) {
                UINT cmd = TrackPopupMenu(sys, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
                if (cmd != 0) SendMessageW(hwnd_, WM_SYSCOMMAND, cmd, 0);
            }
            return;
        }
        if (props.IsLeftButtonPressed()) {
            GetCursorPos(&drag_start_cursor_);
            GetWindowRect(hwnd_, &drag_start_rect_);
            dragging_window_ = true;
            drag_moved_      = false;
            title_drag_zone_.CapturePointer(e.Pointer());
            e.Handled(true);
        }
    });
    title_drag_zone_.PointerMoved([this](auto const&, PointerRoutedEventArgs const& e) {
        if (!dragging_window_) return;
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) {
            dragging_window_ = false;
            title_drag_zone_.ReleasePointerCapture(e.Pointer());
            return;
        }
        POINT cur{};
        GetCursorPos(&cur);
        int dx = cur.x - drag_start_cursor_.x;
        int dy = cur.y - drag_start_cursor_.y;
        if (!drag_moved_ && std::abs(dx) < 3 && std::abs(dy) < 3) return;
        drag_moved_ = true;

        if (IsZoomed(hwnd_)) {
            double ratio = 0.5;
            int max_w = std::max<int>(1, drag_start_rect_.right - drag_start_rect_.left);
            ratio = std::clamp(static_cast<double>(drag_start_cursor_.x - drag_start_rect_.left) / max_w, 0.1, 0.9);
            ShowWindow(hwnd_, SW_RESTORE);
            RECT rest{};
            GetWindowRect(hwnd_, &rest);
            int rw = rest.right - rest.left;
            int new_left = cur.x - static_cast<int>(std::round(rw * ratio));
            int new_top  = cur.y - static_cast<int>(std::round(16.0f * dpi_scale_));
            SetWindowPos(hwnd_, nullptr, new_left, new_top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            GetWindowRect(hwnd_, &drag_start_rect_);
            drag_start_cursor_ = cur;
            return;
        }

        SetWindowPos(hwnd_, nullptr,
            drag_start_rect_.left + dx, drag_start_rect_.top + dy,
            0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        e.Handled(true);
    });
    auto finish_win_drag = [this](PointerRoutedEventArgs const& e) {
        if (!dragging_window_) return;
        bool did_move = drag_moved_;
        dragging_window_ = false;
        drag_moved_      = false;
        title_drag_zone_.ReleasePointerCapture(e.Pointer());
        if (did_move && !IsZoomed(hwnd_)) {
            POINT cur{};
            GetCursorPos(&cur);
            HMONITOR mon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{ sizeof(mi) };
            if (GetMonitorInfoW(mon, &mi) && cur.y <= mi.rcWork.top + 2) {
                ShowWindow(hwnd_, SW_MAXIMIZE);
            }
        }
    };
    title_drag_zone_.PointerReleased([finish_win_drag](auto const&, PointerRoutedEventArgs const& e) { finish_win_drag(e); });
    title_drag_zone_.PointerCaptureLost([this](auto const&, auto const&) { dragging_window_ = false; drag_moved_ = false; });
    title_drag_zone_.DoubleTapped([this](auto const&, auto const&) {
        dragging_window_ = false;
        ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
    });

    top_resize_strip_.PointerEntered([this](auto const&, auto const&) {
        if (!IsZoomed(hwnd_)) SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
    });
    top_resize_strip_.PointerExited([this](auto const&, auto const&) {
        if (!resizing_top_) SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    });
    top_resize_strip_.PointerPressed([this](auto const&, PointerRoutedEventArgs const& e) {
        if (!IsZoomed(hwnd_) && e.GetCurrentPoint(top_resize_strip_).Properties().IsLeftButtonPressed()) {
            GetCursorPos(&drag_start_cursor_);
            GetWindowRect(hwnd_, &drag_start_rect_);
            resizing_top_ = true;
            top_resize_strip_.CapturePointer(e.Pointer());
            SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
            e.Handled(true);
        }
    });
    top_resize_strip_.PointerMoved([this](auto const&, PointerRoutedEventArgs const& e) {
        if (!resizing_top_) return;
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) == 0) {
            resizing_top_ = false;
            top_resize_strip_.ReleasePointerCapture(e.Pointer());
            return;
        }
        POINT cur{};
        GetCursorPos(&cur);
        int dy = cur.y - drag_start_cursor_.y;
        int min_h = static_cast<int>(std::round(480.0f * dpi_scale_));
        int max_top = static_cast<int>(drag_start_rect_.bottom) - min_h;
        int new_top = std::min<int>(static_cast<int>(drag_start_rect_.top) + dy, max_top);
        int new_h   = static_cast<int>(drag_start_rect_.bottom) - new_top;
        SetWindowPos(hwnd_, nullptr,
            drag_start_rect_.left, new_top,
            drag_start_rect_.right - drag_start_rect_.left, new_h,
            SWP_NOZORDER | SWP_NOACTIVATE);
        e.Handled(true);
    });
    top_resize_strip_.PointerReleased([this](auto const&, PointerRoutedEventArgs const& e) {
        if (!resizing_top_) return;
        resizing_top_ = false;
        top_resize_strip_.ReleasePointerCapture(e.Pointer());
        SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    });
    top_resize_strip_.PointerCaptureLost([this](auto const&, auto const&) { resizing_top_ = false; });

    // Caption buttons (sharp 46x32 with #E81123 red Close hover!)
    btn_min_.Click([this](auto const&, auto const&) { ShowWindow(hwnd_, SW_MINIMIZE); });
    btn_max_.Click([this](auto const&, auto const&) { ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE); });
    btn_close_.Click([this](auto const&, auto const&) { PostMessageW(hwnd_, WM_CLOSE, 0, 0); });
    btn_close_.PointerEntered([this](auto const&, auto const&) {
        btn_close_.Background(MakeBrush(0xE81123));
        btn_close_.Foreground(MakeBrush(0xFFFFFF));
    });
    btn_close_.PointerExited([this](auto const&, auto const&) {
        btn_close_.Background(SolidColorBrush(Colors::Transparent()));
        btn_close_.Foreground(MakeBrush(dark_mode_ ? 0xFFFFFF : 0x111111));
    });

    // Navigation controls
    btn_hamburger_.Click([this](auto const&, auto const&) { SetNavCollapsed(!nav_collapsed_); });
    btn_new_mail_.Click([this](auto const&, auto const&) { OpenCompose(true); });
    btn_theme_quick_.Click([this](auto const&, auto const&) {
        dark_mode_ = !dark_mode_;
        ApplyThemeAndAccent();
        RebuildNavList();
        RefreshMessageList();
        SaveSettingsToRegistry();
    });
    btn_settings_.Click([this](auto const&, auto const&) { SetSettingsOpen(!settings_open_); });

    // Resizable Nav & List Splitters
    auto wire_splitter = [&](Border const& sp, bool is_nav) {
        sp.PointerEntered([](auto const&, auto const&) { SetCursor(LoadCursorW(nullptr, IDC_SIZEWE)); });
        sp.PointerExited([](auto const&, auto const&) { SetCursor(LoadCursorW(nullptr, IDC_ARROW)); });
        sp.PointerPressed([this, sp, is_nav](auto const&, PointerRoutedEventArgs const& e) {
            if (is_nav && nav_collapsed_) return;
            sp.CapturePointer(e.Pointer());
            if (is_nav) { dragging_nav_split_ = true; split_start_w_ = nav_width_; }
            else        { dragging_list_split_ = true; split_start_w_ = list_width_; }
            split_start_x_ = e.GetCurrentPoint(root_grid_).Position().X;
            SetCursor(LoadCursorW(nullptr, IDC_SIZEWE));
        });
        sp.PointerMoved([this, is_nav](auto const&, PointerRoutedEventArgs const& e) {
            if ((is_nav && !dragging_nav_split_) || (!is_nav && !dragging_list_split_)) return;
            double dx = e.GetCurrentPoint(root_grid_).Position().X - split_start_x_;
            if (is_nav) {
                nav_width_ = std::clamp(split_start_w_ + dx, 180.0, 380.0);
                col_nav_.Width(GridLength{ nav_width_, GridUnitType::Pixel });
            } else {
                list_width_ = std::clamp(split_start_w_ + dx, 240.0, 520.0);
                col_list_.Width(GridLength{ list_width_, GridUnitType::Pixel });
            }
        });
        sp.PointerReleased([this, sp, is_nav](auto const&, PointerRoutedEventArgs const& e) {
            if ((is_nav && !dragging_nav_split_) || (!is_nav && !dragging_list_split_)) return;
            sp.ReleasePointerCapture(e.Pointer());
            dragging_nav_split_ = dragging_list_split_ = false;
            SaveSettingsToRegistry();
            if (has_active_msg_ && !compose_open_) RenderActiveBody();
            else if (compose_open_ && compose_preview_) UpdateComposePreview();
        });
    };
    wire_splitter(nav_splitter_, true);
    wire_splitter(list_splitter_, false);

    // Filter pivots
    auto set_filter = [this](FilterKind fk) {
        filter_ = fk;
        ind_filter_all_.Visibility(fk == FilterKind::All ? Visibility::Visible : Visibility::Collapsed);
        ind_filter_unread_.Visibility(fk == FilterKind::Unread ? Visibility::Visible : Visibility::Collapsed);
        ind_filter_flagged_.Visibility(fk == FilterKind::Starred ? Visibility::Visible : Visibility::Collapsed);
        RefreshMessageList();
    };
    btn_filter_all_.Click([set_filter](auto const&, auto const&) { set_filter(FilterKind::All); });
    btn_filter_unread_.Click([set_filter](auto const&, auto const&) { set_filter(FilterKind::Unread); });
    btn_filter_flagged_.Click([set_filter](auto const&, auto const&) { set_filter(FilterKind::Starred); });
    btn_list_sync_.Click([this](auto const&, auto const&) { SyncCurrentViewAsync(); });

    tb_search_.TextChanged([this](auto const&, auto const&) { RefreshMessageList(); });

    msg_list_view_.SelectionChanged([this](auto const&, auto const&) {
        if (updating_ui_) return;
        int idx = msg_list_view_.SelectedIndex();
        if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") {
            if (idx >= 0 && static_cast<size_t>(idx) < local_drafts_.size()) {
                OpenLocalDraftInCompose(local_drafts_[static_cast<size_t>(idx)].draft_id);
            }
            return;
        }
        if (idx >= 0 && static_cast<size_t>(idx) < messages_.size()) {
            if (compose_open_) OpenCompose(false);
            OpenInlineReply(false);
            LoadAndShowMessage(messages_[static_cast<size_t>(idx)]);
        }
    });

    // Action bar
    btn_act_reply_.Click([this](auto const&, auto const&) { OpenInlineReply(!inline_reply_open_); });
    btn_act_read_.Click([this](auto const&, auto const&) { if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_SEEN); });
    btn_act_flag_.Click([this](auto const&, auto const&) { if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_FLAGGED); });
    btn_act_sync_.Click([this](auto const&, auto const&) { SyncCurrentViewAsync(); });

    // Inline reply buttons
    btn_inline_discard_.Click([this](auto const&, auto const&) { OpenInlineReply(false); });
    btn_inline_send_.Click([this](auto const&, auto const&) {
        if (sending_ || !has_active_msg_) return;
        std::string subj = active_msg_.subject;
        if (subj.rfind("Re:", 0) != 0 && subj.rfind("RE:", 0) != 0) subj = "Re: " + subj;
        SendMailAsync(active_msg_.account_id, active_msg_.from_email, subj,
                      WToUtf8(tb_inline_reply_.Text().c_str()), active_msg_.message_id, true, true);
    });

    // Free text selection + hyperlink click + right-click copy menu inside Direct2D rendered email body
    body_image_.PointerPressed([this](auto const&, PointerRoutedEventArgs const& e) {
        auto pt_obj = e.GetCurrentPoint(body_image_);
        if (!pt_obj.Properties().IsLeftButtonPressed()) return;
        auto pt = pt_obj.Position();
        html_selecting_ = true;
        html_dragged_ = false;
        html_sel_down_x_ = pt.X;
        html_sel_down_y_ = pt.Y;
        ClearHtmlSelection();
        body_image_.CapturePointer(e.Pointer());
        e.Handled(true);
    });
    body_image_.PointerMoved([this](auto const&, PointerRoutedEventArgs const& e) {
        if (!html_selecting_) return;
        auto pt = e.GetCurrentPoint(body_image_).Position();
        if (!html_dragged_ && (std::fabs(pt.X - html_sel_down_x_) > 3.0f || std::fabs(pt.Y - html_sel_down_y_) > 3.0f)) {
            html_dragged_ = true;
        }
        if (html_dragged_) {
            ApplyHtmlSelection(html_renderer_.SelectRange(html_sel_down_x_, html_sel_down_y_, pt.X, pt.Y));
        }
    });
    body_image_.PointerReleased([this](auto const&, PointerRoutedEventArgs const& e) {
        auto pt = e.GetCurrentPoint(body_image_).Position();
        bool was_dragged = html_dragged_;
        if (html_selecting_) {
            html_selecting_ = false;
            html_dragged_ = false;
            body_image_.ReleasePointerCapture(e.Pointer());
        }
        if (!was_dragged) {
            std::string url = html_renderer_.HitTestLink(pt.X, pt.Y);
            if (!url.empty()) {
                std::wstring wurl = Utf8ToW(url.c_str());
                ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                ShowToast(L"Opened Link", wurl);
            }
        }
    });
    body_image_.PointerCaptureLost([this](auto const&, auto const&) {
        html_selecting_ = false;
        html_dragged_ = false;
    });
    body_image_.DoubleTapped([this](auto const&, DoubleTappedRoutedEventArgs const& e) {
        auto pt = e.GetPosition(body_image_);
        ApplyHtmlSelection(html_renderer_.SelectWord(pt.X, pt.Y));
        e.Handled(true);
    });
    body_image_.RightTapped([this](auto const&, RightTappedRoutedEventArgs const& e) {
        MenuFlyout flyout;
        MenuFlyoutItem copy_item;
        copy_item.Text(L"Copy");
        copy_item.IsEnabled(!html_selected_text_.empty());
        copy_item.Click([this](auto const&, auto const&) {
            if (!html_selected_text_.empty() && BurnMail::WinCommon::CopyUtf8ToClipboard(hwnd_, html_selected_text_)) {
                ShowToast(L"Copied", L"Selected text copied to clipboard");
            }
        });
        MenuFlyoutItem all_item;
        all_item.Text(L"Select All");
        all_item.Click([this](auto const&, auto const&) {
            ApplyHtmlSelection(html_renderer_.SelectAll());
        });
        flyout.Items().Append(copy_item);
        flyout.Items().Append(all_item);
        flyout.ShowAt(body_image_, e.GetPosition(body_image_));
        e.Handled(true);
    });
    root_grid_.KeyDown([this](auto const&, KeyRoutedEventArgs const& e) {
        bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if (!ctrl || settings_open_ || compose_open_ || !has_active_msg_) return;
        auto focused = FocusManager::GetFocusedElement(root_grid_.XamlRoot());
        if (focused && (focused.try_as<TextBox>() || focused.try_as<PasswordBox>())) return;
        if (e.Key() == winrt::Windows::System::VirtualKey::C && !html_selected_text_.empty()) {
            if (BurnMail::WinCommon::CopyUtf8ToClipboard(hwnd_, html_selected_text_)) {
                ShowToast(L"Copied", L"Selected text copied to clipboard");
            }
            e.Handled(true);
        } else if (e.Key() == winrt::Windows::System::VirtualKey::A && html_renderer_.HasDocument()) {
            ApplyHtmlSelection(html_renderer_.SelectAll());
            e.Handled(true);
        }
    });

    // Compose view buttons
    tb_comp_body_.TextChanged([this](auto const&, auto const&) { ScheduleComposeLspSync(); });
    btn_comp_save_draft_.Click([this](auto const&, auto const&) { SaveCurrentDraft(); });
    btn_comp_discard_.Click([this](auto const&, auto const&) {
        if (!active_draft_id_.empty() && client_) {
            BurnMail::UiCommon::DeleteLocalDraft(client_, active_draft_id_);
            active_draft_id_.clear();
            RebuildNavList();
            if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
        }
        OpenCompose(false);
    });
    btn_comp_attach_.Click([this](auto const&, auto const&) { PickComposeAttachments(); });
    btn_comp_md_.Click([this](auto const&, auto const&) {
        compose_markdown_ = !compose_markdown_;
        btn_comp_md_.Content(box_value(compose_markdown_ ? L"Markdown: On" : L"Markdown: Off"));
        if (compose_preview_) UpdateComposePreview();
    });
    btn_comp_write_.Click([this](auto const&, auto const&) {
        compose_preview_ = false;
        tb_comp_body_.Visibility(Visibility::Visible);
        root_grid_.FindName(L"PreviewBorder").as<Border>().Visibility(Visibility::Collapsed);
    });
    btn_comp_preview_.Click([this](auto const&, auto const&) {
        compose_preview_ = true;
        tb_comp_body_.Visibility(Visibility::Collapsed);
        root_grid_.FindName(L"PreviewBorder").as<Border>().Visibility(Visibility::Visible);
        UpdateComposePreview();
    });
    btn_comp_send_.Click([this](auto const&, auto const&) {
        if (sending_ || accounts_.empty()) return;
        int from_i = std::max(0, cb_comp_from_.SelectedIndex());
        const auto& from = accounts_[static_cast<size_t>(from_i % static_cast<int>(accounts_.size()))];
        SendMailAsync(from.account_id, WToUtf8(tb_comp_to_.Text().c_str()),
                      WToUtf8(tb_comp_subj_.Text().c_str()), WToUtf8(tb_comp_body_.Text().c_str()),
                      "", false, compose_markdown_);
    });

    // Settings overlay
    settings_backdrop_.PointerPressed([this](auto const&, auto const&) { SetSettingsOpen(false); });
    btn_settings_close_.Click([this](auto const&, auto const&) { SetSettingsOpen(false); });
    ts_dark_mode_.Toggled([this](auto const&, auto const&) {
        if (updating_ui_) return;
        dark_mode_ = ts_dark_mode_.IsOn();
        ApplyThemeAndAccent();
        RebuildNavList();
        RefreshMessageList();
        SaveSettingsToRegistry();
    });
    ts_acrylic_.Toggled([this](auto const&, auto const&) {
        if (updating_ui_) return;
        acrylic_enabled_ = ts_acrylic_.IsOn();
        ApplyThemeAndAccent();
        SaveSettingsToRegistry();
    });
    btn_ui_switch_.Click([this](auto const&, auto const&) {
        int idx = std::clamp(cb_ui_era_.SelectedIndex(), 0, BurnMail::Windows::kUiEraCount - 1);
        auto era = static_cast<BurnMail::Windows::UiEra>(idx);
        bool should_exit = false;
        if (!BurnMail::Windows::SwitchUiAndRestart(era, BurnMail::Windows::UiEra::Fluent1, &should_exit)) {
            ShowToast(L"UI Not Available", L"That UI binary is not bundled in this package.");
        } else if (should_exit) {
            really_quit_ = true;
            tray_.Shutdown();
            DestroyWindow(hwnd_);
        } else {
            ShowToast(L"Preference Saved", BurnMail::Windows::UiEraDisplayName(era));
        }
    });

    cb_auto_refresh_.SelectionChanged([this](auto const&, auto const&) {
        if (updating_ui_) return;
        int idx = std::clamp(cb_auto_refresh_.SelectedIndex(), 0, static_cast<int>(BurnMail::UiCommon::kAutoRefreshPresets.size()) - 1);
        int mins = BurnMail::UiCommon::kAutoRefreshPresets[static_cast<size_t>(idx)];
        ConfigureAutoRefreshTimer(mins, true);
        ShowToast(L"Auto-Refresh Updated", L"Inbox refresh: " + BurnMail::UiCommon::FormatAutoRefreshLabelW(mins));
    });

    btn_acc_ms_oauth_.Click([this](auto const&, auto const&) {
        StartOutlookOAuthFlow(ts_acc_direct_ && ts_acc_direct_.IsOn() ? true : current_direct_proxy_,
                              WToUtf8(tb_acc_email_.Text().c_str()));
    });

    btn_export_qr_.Click([this](auto const&, auto const&) {
        auto payload = BurnMail::Uri::BuildConfigPayloadFromAccounts(
            accounts_, auto_refresh_minutes_, dark_mode_ ? "Dark" : "Light");
        BurnMail::WinUi::ShowConfigExportQrDialog(hwnd_, payload);
    });

    btn_acc_add_toggle_.Click([this](auto const&, auto const&) {
        acc_add_mode_ = !acc_add_mode_;
        acc_add_form_.Visibility(acc_add_mode_ ? Visibility::Visible : Visibility::Collapsed);
        acc_list_panel_.Visibility(acc_add_mode_ ? Visibility::Collapsed : Visibility::Visible);
        btn_acc_add_toggle_.Content(box_value(acc_add_mode_ ? L"Back to List" : L"+ Add Account"));
    });
    btn_acc_save_.Click([this](auto const&, auto const&) {
        SavedAccount acc;
        acc.email        = WToUtf8(tb_acc_email_.Text().c_str());
        acc.account_id   = acc.email;
        acc.password     = WToUtf8(pb_acc_pass_.Password().c_str());
        acc.imap_host    = WToUtf8(tb_acc_imap_.Text().c_str());
        acc.smtp_host    = WToUtf8(tb_acc_smtp_.Text().c_str());
        acc.direct_proxy = ts_acc_direct_.IsOn();
        if (acc.email.empty() || acc.imap_host.empty() || acc.password.empty()) {
            ShowToast(L"Missing Fields", L"Fill Email, Password, and IMAP Server.");
            return;
        }
        if (acc.smtp_host.empty()) acc.smtp_host = acc.imap_host;
        EnsureClientOpen(acc.direct_proxy);
        for (const auto& ex : accounts_) RegisterAccountInCore(ex);
        if (RegisterAccountInCore(acc)) {
            SaveAccountToVault(acc);
            bool found = false;
            for (auto& ex : accounts_) if (ex.account_id == acc.account_id) { ex = acc; found = true; break; }
            if (!found) accounts_.push_back(acc);
            acc_add_mode_ = false;
            acc_add_form_.Visibility(Visibility::Collapsed);
            acc_list_panel_.Visibility(Visibility::Visible);
            btn_acc_add_toggle_.Content(box_value(L"+ Add account"));
            tb_acc_email_.Text(L"");
            pb_acc_pass_.Password(L"");
            RefreshSettingsAccountsList();
            RebuildNavList();
            RefreshAccountFoldersAsync(acc.account_id, true);
            SyncCurrentViewAsync();
            ShowToast(L"Account Connected", Utf8ToW(acc.email.c_str()));
        }
    });
}

void Fluent1App::ApplyThemeAndAccent() {
    updating_ui_ = true;
    const auto& ac = kAccents[std::clamp(accent_idx_, 0, kAccentCount - 1)];
    auto accent_brush = MakeBrush(ac.rgb);

    root_grid_.RequestedTheme(dark_mode_ ? ElementTheme::Dark : ElementTheme::Light);

    // Real Windows 10 Fluent 1.0 HostBackdrop Acrylic on Left Navigation Pane!
    if (acrylic_enabled_) {
        AcrylicBrush ac_brush;
        ac_brush.BackgroundSource(AcrylicBackgroundSource::HostBackdrop);
        ac_brush.TintColor(HexColor(dark_mode_ ? 0x1F1F1F : 0xF2F2F2));
        ac_brush.TintOpacity(dark_mode_ ? 0.78 : 0.72);
        ac_brush.FallbackColor(HexColor(dark_mode_ ? 0x1F1F1F : 0xE6E6E6));
        nav_pane_bg_.Background(ac_brush);
    } else {
        nav_pane_bg_.Background(MakeBrush(dark_mode_ ? 0x1F1F1F : 0xF2F2F2));
    }

    auto title_right = root_grid_.FindName(L"TitleRightBg").as<Grid>();
    auto list_bg     = MakeBrush(dark_mode_ ? 0x171717 : 0xFAFAFA);
    auto read_bg     = MakeBrush(dark_mode_ ? 0x141414 : 0xFFFFFF);
    auto divider_br  = MakeBrush(dark_mode_ ? 0x2B2B2B : 0xE1E1E1);

    title_right.Background(read_bg);
    list_pane_bg_.Background(list_bg);
    reading_pane_bg_.Background(read_bg);
    nav_splitter_.Background(list_bg);
    nav_splitter_.BorderBrush(divider_br);
    list_splitter_.Background(read_bg);
    list_splitter_.BorderBrush(divider_br);
    settings_drawer_.Background(MakeBrush(dark_mode_ ? 0x1F1F1F : 0xF3F3F3));
    inline_reply_card_.Background(MakeBrush(dark_mode_ ? 0x1E1E1E : 0xF7F7F7));
    toast_card_.Background(MakeBrush(dark_mode_ ? 0x242424 : 0xFFFFFF));

    if (auto gnm = root_grid_.FindName(L"GlyphNewMail").try_as<TextBlock>()) {
        gnm.Foreground(accent_brush);
    }

    auto fg = MakeBrush(dark_mode_ ? 0xFFFFFF : 0x111111);
    btn_min_.Foreground(fg);
    btn_max_.Foreground(fg);
    btn_close_.Foreground(fg);
    title_brand_tb_.Foreground(fg);

    glyph_theme_quick_.Text(dark_mode_ ? L"\uE706" : L"\uE708");
    lbl_theme_quick_.Text(dark_mode_ ? L"Light mode" : L"Dark mode");

    // Accent styling across Fluent 1.0 indicators & primary buttons
    if (nav_active_pill_) nav_active_pill_.Background(accent_brush);
    ind_filter_all_.Background(accent_brush);
    ind_filter_unread_.Background(accent_brush);
    ind_filter_flagged_.Background(accent_brush);
    sync_progress_.Foreground(accent_brush);
    read_avatar_bg_.Background(accent_brush);
    btn_inline_send_.Background(accent_brush);
    btn_comp_send_.Background(accent_brush);
    btn_acc_add_toggle_.Background(accent_brush);
    if (btn_acc_ms_oauth_) btn_acc_ms_oauth_.Background(accent_brush);
    btn_acc_save_.Background(accent_brush);
    btn_ui_switch_.Background(accent_brush);
    toast_accent_bar_.Background(accent_brush);

    // Highlight active swatch border
    for (uint32_t i = 0; i < accent_swatches_panel_.Children().Size(); ++i) {
        if (auto sw = accent_swatches_panel_.Children().GetAt(i).try_as<Button>()) {
            sw.BorderBrush(static_cast<int>(i) == accent_idx_
                ? MakeBrush(dark_mode_ ? 0xFFFFFF : 0x000000)
                : SolidColorBrush(Colors::Transparent()));
        }
    }

    ts_dark_mode_.IsOn(dark_mode_);
    ts_acrylic_.IsOn(acrylic_enabled_);

    // Update Win10/11 immersive dark titlebar attribute for OS border tint
    BOOL dark_val = dark_mode_ ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark_val, sizeof(dark_val));

    updating_ui_ = false;
}

void Fluent1App::ApplyNavLabelOpacity(double alpha, bool show_labels) {
    auto vis = show_labels ? Visibility::Visible : Visibility::Collapsed;
    double tx = (1.0 - alpha) * -10.0;
    auto apply_el = [&](UIElement const& el) {
        if (!el) return;
        el.Visibility(vis);
        el.Opacity(alpha);
        auto tf = el.RenderTransform().try_as<TranslateTransform>();
        if (!tf) {
            tf = TranslateTransform();
            el.RenderTransform(tf);
        }
        tf.X(tx);
    };
    apply_el(title_brand_tb_);
    apply_el(lbl_new_mail_);
    apply_el(lbl_theme_quick_);
    apply_el(lbl_settings_);
    for (auto& w : nav_row_widgets_) {
        if (w.label) apply_el(w.label);
    }
    for (auto& hdr : nav_account_headers_) {
        if (hdr) apply_el(hdr);
    }
}

void Fluent1App::SetNavCollapsed(bool collapsed) {
    if (nav_collapsed_ == collapsed && !nav_animating_) return;
    nav_collapsed_ = collapsed;

    // Subtle Fluent 1.0 tactile bounce on the hamburger glyph
    if (glyph_hamburger_) {
        if (auto st = glyph_hamburger_.RenderTransform().try_as<ScaleTransform>()) {
            Storyboard hsb;
            DoubleAnimationUsingKeyFrames kf;
            LinearDoubleKeyFrame k0; k0.KeyTime(KeyTimeHelper::FromTimeSpan(std::chrono::milliseconds(0)));   k0.Value(1.0);
            LinearDoubleKeyFrame k1; k1.KeyTime(KeyTimeHelper::FromTimeSpan(std::chrono::milliseconds(70)));  k1.Value(0.80);
            LinearDoubleKeyFrame k2; k2.KeyTime(KeyTimeHelper::FromTimeSpan(std::chrono::milliseconds(190))); k2.Value(1.0);
            kf.KeyFrames().Append(k0);
            kf.KeyFrames().Append(k1);
            kf.KeyFrames().Append(k2);
            Storyboard::SetTarget(kf, st);
            Storyboard::SetTargetProperty(kf, L"ScaleX");
            hsb.Children().Append(kf);
            hsb.Begin();
        }
    }

    nav_anim_from_w_ = col_nav_.Width().Value;
    nav_anim_to_w_   = collapsed ? 48.0 : nav_width_;
    nav_anim_cur_w_  = nav_anim_from_w_;
    nav_anim_start_  = std::chrono::steady_clock::now();

    if (!collapsed) {
        // Show labels & headers immediately at low opacity so they smoothly glide in as the pane opens
        ApplyNavLabelOpacity(0.0, true);
        for (auto& w : nav_row_widgets_) {
            if (w.btn) ToolTipService::SetToolTip(w.btn, nullptr);
        }
    } else {
        for (auto& w : nav_row_widgets_) {
            if (w.btn) ToolTipService::SetToolTip(w.btn, box_value(w.item.label));
        }
    }

    if (!nav_animating_) {
        nav_animating_ = true;
        nav_render_token_ = CompositionTarget::Rendering([this](auto const&, auto const&) {
            OnNavAnimTick();
        });
    }
}

void Fluent1App::OnNavAnimTick() {
    if (!nav_animating_) return;
    constexpr double kDurationMs = 220.0;
    double elapsed = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - nav_anim_start_).count();
    double t = std::clamp(elapsed / kDurationMs, 0.0, 1.0);
    // Authentic Fluent Design deceleration curve: Cubic EaseOut (1 - (1 - t)^3)
    double inv = 1.0 - t;
    double ease = 1.0 - inv * inv * inv;

    nav_anim_cur_w_ = nav_anim_from_w_ + (nav_anim_to_w_ - nav_anim_from_w_) * ease;
    col_nav_.Width(GridLength{ nav_anim_cur_w_, GridUnitType::Pixel });

    double label_alpha = nav_collapsed_
        ? std::clamp(1.0 - t * 2.2, 0.0, 1.0)
        : std::clamp((t - 0.12) / 0.88, 0.0, 1.0);
    ApplyNavLabelOpacity(label_alpha, true);

    if (t >= 1.0) {
        CompositionTarget::Rendering(nav_render_token_);
        nav_animating_ = false;
        col_nav_.Width(GridLength{ nav_anim_to_w_, GridUnitType::Pixel });
        ApplyNavLabelOpacity(nav_collapsed_ ? 0.0 : 1.0, !nav_collapsed_);
        // Re-align the floating accent pill after headers collapse/expand
        PostUiTask([this]() {
            UpdateNavPillPosition(true);
            if (has_active_msg_ && !compose_open_) RenderActiveBody();
        });
    }
}

void Fluent1App::UpdateNavPillPosition(bool animate) {
    if (!nav_active_pill_ || !nav_pill_transform_) return;
    Button sel_btn{ nullptr };
    int sel_idx = -1;
    for (int i = 0; i < static_cast<int>(nav_row_widgets_.size()); ++i) {
        const auto& item = nav_row_widgets_[static_cast<size_t>(i)].item;
        bool selected = (item.is_unified && active_nav_.is_unified)
            || (!item.is_unified && !active_nav_.is_unified
                && item.account_id == active_nav_.account_id && item.folder_id == active_nav_.folder_id);
        if (selected) {
            sel_btn = nav_row_widgets_[static_cast<size_t>(i)].btn;
            sel_idx = i;
            break;
        }
    }
    if (!sel_btn) {
        nav_active_pill_.Visibility(Visibility::Collapsed);
        return;
    }

    double target_y = 0.0;
    bool got_pos = false;
    try {
        if (sel_btn.ActualHeight() > 1.0 && nav_items_panel_.ActualHeight() > 1.0) {
            auto pt = sel_btn.TransformToVisual(nav_items_panel_).TransformPoint(Point{ 0.0f, 0.0f });
            target_y = static_cast<double>(pt.Y) + (sel_btn.ActualHeight() - 22.0) * 0.5;
            got_pos = true;
        }
    } catch (...) {}

    if (!got_pos) {
        // Fallback estimate before first layout pass
        double y = 0.0;
        for (uint32_t ci = 0; ci < nav_items_panel_.Children().Size(); ++ci) {
            auto child = nav_items_panel_.Children().GetAt(ci);
            if (child == sel_btn) {
                target_y = y + 9.0;
                break;
            }
            if (child.Visibility() == Visibility::Visible) {
                y += child.try_as<Button>() ? 41.0 : 33.0;
            }
        }
    }

    nav_active_pill_.Visibility(Visibility::Visible);
    if (!animate || nav_pill_y_ < 0.0 || std::abs(target_y - nav_pill_y_) < 0.5) {
        nav_pill_transform_.TranslateY(target_y);
        nav_pill_transform_.ScaleY(1.0);
        nav_pill_y_ = target_y;
        return;
    }

    double old_y = nav_pill_y_;
    nav_pill_y_ = target_y;

    // Signature Fluent Design connected NavigationView indicator slide + stretch animation!
    Storyboard sb;
    ExponentialEase exp_ease;
    exp_ease.EasingMode(EasingMode::EaseOut);
    exp_ease.Exponent(4.5);

    DoubleAnimation move_y;
    move_y.From(old_y);
    move_y.To(target_y);
    move_y.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(250)));
    move_y.EasingFunction(exp_ease);
    Storyboard::SetTarget(move_y, nav_pill_transform_);
    Storyboard::SetTargetProperty(move_y, L"TranslateY");

    double stretch = std::clamp(1.0 + std::abs(target_y - old_y) / 140.0, 1.25, 2.2);
    DoubleAnimationUsingKeyFrames scale_y;
    LinearDoubleKeyFrame s0; s0.KeyTime(KeyTimeHelper::FromTimeSpan(std::chrono::milliseconds(0)));   s0.Value(1.0);
    LinearDoubleKeyFrame s1; s1.KeyTime(KeyTimeHelper::FromTimeSpan(std::chrono::milliseconds(85)));  s1.Value(stretch);
    LinearDoubleKeyFrame s2; s2.KeyTime(KeyTimeHelper::FromTimeSpan(std::chrono::milliseconds(250))); s2.Value(1.0);
    scale_y.KeyFrames().Append(s0);
    scale_y.KeyFrames().Append(s1);
    scale_y.KeyFrames().Append(s2);
    Storyboard::SetTarget(scale_y, nav_pill_transform_);
    Storyboard::SetTargetProperty(scale_y, L"ScaleY");

    sb.Children().Append(move_y);
    sb.Children().Append(scale_y);
    sb.Begin();
}

void Fluent1App::UpdateNavSelection(bool animate) {
    auto accent_brush = MakeBrush(kAccents[std::clamp(accent_idx_, 0, kAccentCount - 1)].rgb);
    auto fg_brush     = MakeBrush(dark_mode_ ? 0xFFFFFF : 0x111111);
    auto sel_bg       = MakeBrush(dark_mode_ ? 0xFFFFFF : 0x000000, dark_mode_ ? 24 : 18);

    for (auto& w : nav_row_widgets_) {
        bool selected = (w.item.is_unified && active_nav_.is_unified)
            || (!w.item.is_unified && !active_nav_.is_unified
                && w.item.account_id == active_nav_.account_id && w.item.folder_id == active_nav_.folder_id);
        w.btn.Background(selected ? sel_bg : SolidColorBrush(Colors::Transparent()));
        w.icon.Foreground(selected ? accent_brush : fg_brush);
        if (w.label) {
            w.label.FontWeight(selected ? FontWeights::SemiBold() : FontWeights::Normal());
        }
    }
    UpdateNavPillPosition(animate);
}

void Fluent1App::SetSettingsOpen(bool open) {
    settings_open_ = open;
    if (open) {
        RefreshSettingsAccountsList();
        settings_overlay_.Visibility(Visibility::Visible);
    }

    Storyboard sb;
    DoubleAnimation anim;
    anim.From(open ? 348.0 : 0.0);
    anim.To(open ? 0.0 : 348.0);
    anim.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(200)));
    CubicEase ease;
    ease.EasingMode(EasingMode::EaseOut);
    anim.EasingFunction(ease);
    Storyboard::SetTarget(anim, settings_transform_);
    Storyboard::SetTargetProperty(anim, L"X");
    sb.Children().Append(anim);
    if (!open) {
        sb.Completed([this](auto const&, auto const&) {
            if (!settings_open_) settings_overlay_.Visibility(Visibility::Collapsed);
        });
    }
    sb.Begin();
}

void Fluent1App::AnimateEntrance(UIElement const& el) {
    auto tf = el.RenderTransform().try_as<TranslateTransform>();
    if (!tf) {
        tf = TranslateTransform();
        el.RenderTransform(tf);
    }
    Storyboard sb;
    CubicEase ease;
    ease.EasingMode(EasingMode::EaseOut);

    DoubleAnimation op;
    op.From(0.0);
    op.To(1.0);
    op.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(190)));
    op.EasingFunction(ease);
    Storyboard::SetTarget(op, el);
    Storyboard::SetTargetProperty(op, L"Opacity");

    DoubleAnimation ty;
    ty.From(12.0);
    ty.To(0.0);
    ty.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(210)));
    ty.EasingFunction(ease);
    Storyboard::SetTarget(ty, tf);
    Storyboard::SetTargetProperty(ty, L"Y");

    sb.Children().Append(op);
    sb.Children().Append(ty);
    sb.Begin();
}

void Fluent1App::RefreshSettingsAccountsList() {
    acc_list_panel_.Children().Clear();
    if (accounts_.empty()) {
        TextBlock tb;
        tb.Text(L"No accounts connected yet.");
        tb.FontSize(13);
        tb.Opacity(0.65);
        acc_list_panel_.Children().Append(tb);
        return;
    }

    auto reveal_style = LookupStyle(L"ButtonRevealStyle");
    for (const auto& acc : accounts_) {
        Border card;
        card.BorderThickness(Thickness{ 1, 1, 1, 1 });
        card.BorderBrush(MakeBrush(0x808080, 52));
        card.Background(MakeBrush(dark_mode_ ? 0x262626 : 0xFFFFFF));
        card.Padding(Thickness{ 12, 10, 10, 10 });

        Grid g;
        ColumnDefinition c0, c1;
        c0.Width(GridLength{ 1.0, GridUnitType::Star });
        c1.Width(GridLengthHelper::Auto());
        g.ColumnDefinitions().Append(c0);
        g.ColumnDefinitions().Append(c1);

        StackPanel sp;
        TextBlock em;
        em.Text(Utf8ToW(acc.email.c_str()));
        em.FontSize(13.5);
        em.FontWeight(FontWeights::SemiBold());
        em.TextTrimming(TextTrimming::CharacterEllipsis);
        TextBlock hs;
        std::string host_meta = acc.imap_host;
        if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2) host_meta += "  (OAuth 2.0)";
        hs.Text(Utf8ToW(host_meta.c_str()));
        hs.FontSize(11.5);
        hs.Opacity(0.68);
        sp.Children().Append(em);
        sp.Children().Append(hs);
        Grid::SetColumn(sp, 0);

        Button rem;
        rem.Content(box_value(L"Remove"));
        rem.Height(30);
        rem.Padding(Thickness{ 10, 0, 10, 0 });
        rem.CornerRadius(CornerRadius{ 0, 0, 0, 0 });
        rem.Background(SolidColorBrush(Colors::Transparent()));
        rem.BorderThickness(Thickness{ 1, 1, 1, 1 });
        if (reveal_style) rem.Style(reveal_style);
        std::string aid = acc.account_id;
        rem.Click([this, aid](auto const&, auto const&) {
            if (client_) bm_account_remove(client_, aid.c_str(), nullptr);
            RemoveAccountFromVault(aid);
            accounts_.erase(std::remove_if(accounts_.begin(), accounts_.end(),
                [&](const SavedAccount& a) { return a.account_id == aid; }), accounts_.end());
            folders_by_account_.erase(aid);
            RefreshSettingsAccountsList();
            RebuildNavList();
            RefreshMessageList();
            ShowToast(L"Account Removed", Utf8ToW(aid.c_str()));
        });
        Grid::SetColumn(rem, 1);

        g.Children().Append(sp);
        g.Children().Append(rem);
        card.Child(g);
        acc_list_panel_.Children().Append(card);
    }
}

void Fluent1App::PostUiTask(std::function<void()> fn) {
    {
        std::lock_guard<std::mutex> lock(ui_mutex_);
        ui_tasks_.push_back(std::move(fn));
    }
    if (hwnd_) PostMessageW(hwnd_, WM_APP_UITASK, 0, 0);
}

void Fluent1App::DrainUiTasks() {
    std::vector<std::function<void()>> batch;
    {
        std::lock_guard<std::mutex> lock(ui_mutex_);
        batch.swap(ui_tasks_);
    }
    for (auto& fn : batch) if (fn) fn();
}

void Fluent1App::ShowToast(const std::wstring& title, const std::wstring& body) {
    toast_title_tb_.Text(title);
    toast_body_tb_.Text(body);
    toast_card_.Visibility(Visibility::Visible);
    toast_timer_.Stop();
    toast_timer_.Start();
}

void BURNMAIL_CALL Fluent1App::OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data) {
    BurnMail::UiCommon::PersistRefreshedTokensToVault<SavedAccount>(account_id, new_tokens);
    auto* self = static_cast<Fluent1App*>(user_data);
    if (!self || !account_id || !new_tokens) return;
    std::string aid = account_id;
    std::string at = (new_tokens->access_token) ? new_tokens->access_token : "";
    std::string rt = (new_tokens->refresh_token) ? new_tokens->refresh_token : "";
    int64_t exp = new_tokens->expires_at_ms;
    self->PostUiTask([self, aid, at, rt, exp]() {
        for (auto& a : self->accounts_) {
            if (a.account_id == aid) {
                if (!at.empty()) a.access_token = at;
                if (!rt.empty()) a.refresh_token = rt;
                if (exp > 0) a.token_expires_at_ms = exp;
                break;
            }
        }
    });
}

void Fluent1App::ConfigureAutoRefreshTimer(int minutes, bool persist) {
    auto_refresh_minutes_ = BurnMail::UiCommon::NormalizeAutoRefreshMinutes(minutes);
    if (persist) {
        BurnMail::UiCommon::SaveAutoRefreshMinutes(auto_refresh_minutes_);
    }
    if (!auto_refresh_timer_) return;
    auto_refresh_timer_.Stop();
    if (auto_refresh_minutes_ > 0) {
        auto_refresh_timer_.Interval(std::chrono::minutes(auto_refresh_minutes_));
        auto_refresh_timer_.Start();
    }
}

void Fluent1App::StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email) {
    if (oauth_in_progress_) {
        ShowToast(L"Microsoft Sign-In", L"Sign-in is already waiting in your browser.");
        return;
    }
    oauth_in_progress_ = true;
    status_sub_tb_.Text(L"Waiting for Microsoft sign-in...");
    ShowToast(L"Sign in with Microsoft", L"Complete sign-in in your browser to connect Outlook.");

    std::thread([this, direct_proxy, hint_email]() {
        auto res = BurnMail::UiCommon::RunOutlookOAuthSignIn<SavedAccount>(direct_proxy, hint_email);
        PostUiTask([this, res = std::move(res)]() mutable {
            oauth_in_progress_ = false;
            if (!res.ok) {
                status_sub_tb_.Text(L"Sign-in failed");
                ShowToast(L"Microsoft Sign-In Failed", Utf8ToW(res.error.c_str()));
                return;
            }
            if (!EnsureClientOpen(res.account.direct_proxy)) return;
            for (const auto& ex : accounts_) RegisterAccountInCore(ex);
            if (!RegisterAccountInCore(res.account)) return;

            SaveAccountToVault(res.account);
            bool found = false;
            for (auto& ex : accounts_) {
                if (ex.account_id == res.account.account_id) { ex = res.account; found = true; break; }
            }
            if (!found) accounts_.push_back(res.account);

            acc_add_mode_ = false;
            acc_add_form_.Visibility(Visibility::Collapsed);
            acc_list_panel_.Visibility(Visibility::Visible);
            btn_acc_add_toggle_.Content(box_value(L"+ Add Account"));
            RefreshSettingsAccountsList();
            RebuildNavList();
            RefreshAccountFoldersAsync(res.account.account_id, true);
            SyncCurrentViewAsync();
            ShowToast(L"Outlook Connected", Utf8ToW(res.account.email.c_str()));
        });
    }).detach();
}

void Fluent1App::SyncIdleWatchers() {
    auto alive = alive_;
    idle_watch_.SetCallback([this, alive](const std::string& account_id, const std::string& folder_id, bm_watch_event_kind_t kind) {
        if (!alive->load(std::memory_order_acquire)) return;
        if (kind == BM_WATCH_NEW_MAIL || kind == BM_WATCH_FLAGS_CHANGED) {
            PostUiTask([this, alive, account_id, folder_id, kind]() {
                if (!alive->load(std::memory_order_acquire)) return;
                if (kind == BM_WATCH_NEW_MAIL) {
                    std::wstring who = Utf8ToW(EmailForAccountId(account_id).c_str());
                    tray_.ShowNotification(L"New Mail in BurnMail",
                        who + L" (" + Utf8ToW(folder_id.c_str()) + L")");
                }
                if (syncing_ || !client_) return;
                SyncCurrentViewAsync();
            });
        }
    });
    std::vector<std::string> ids;
    ids.reserve(accounts_.size());
    for (const auto& a : accounts_) ids.push_back(a.account_id);
    idle_watch_.SyncAccounts(client_, ids);
}

bool Fluent1App::EnsureClientOpen(bool direct_proxy) {
    if (client_ && current_direct_proxy_ == direct_proxy) return true;
    idle_watch_.StopAll();
    if (client_) { bm_client_destroy(client_); client_ = nullptr; }

    bm_client_options_t opts{};
    opts.struct_size        = sizeof(opts);
    std::string db_path = BurnMail::WinCommon::ResolveAppDataDbPath("burnmail_fluent1.db");
    opts.db_path            = db_path.c_str();
    opts.proxy.mode         = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
    opts.on_token_refreshed = &Fluent1App::OnTokenRefreshedStatic;
    opts.user_data          = this;
    bm_error_t* err         = nullptr;
    if (bm_client_create(&opts, &client_, &err) != BM_OK) {
        ShowToast(L"Core Error", Utf8ToW(err ? err->message : "Core open failed"));
        bm_error_free(err);
        return false;
    }
    current_direct_proxy_ = direct_proxy;
    html_renderer_.SetDirectProxy(direct_proxy);
    preview_renderer_.SetDirectProxy(direct_proxy);
    return true;
}

bool Fluent1App::RegisterAccountInCore(const SavedAccount& acc) {
    if (!client_) return false;
    bm_error_t* err = nullptr;
    if (BurnMail::UiCommon::UpsertAccountToClient(client_, acc, &err) != BM_OK) {
        ShowToast(L"Account Error", Utf8ToW(err ? err->message : "Account upsert failed"));
        bm_error_free(err);
        return false;
    }
    return true;
}

std::string Fluent1App::EmailForAccountId(const std::string& id) const {
    for (const auto& a : accounts_) if (a.account_id == id) return a.email;
    return id;
}

void Fluent1App::RebuildNavList() {
    nav_items_.clear();
    nav_row_widgets_.clear();
    nav_account_headers_.clear();
    nav_items_panel_.Children().Clear();
    if (accounts_.empty()) {
        if (nav_active_pill_) nav_active_pill_.Visibility(Visibility::Collapsed);
        SyncIdleWatchers();
        return;
    }
    SyncIdleWatchers();

    local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
    std::wstring dlbl = local_drafts_.empty()
        ? L"Local Drafts"
        : (L"Local Drafts (" + std::to_wstring(local_drafts_.size()) + L")");

    nav_items_.push_back({ true, false, "", "INBOX", "All Inboxes", L"All Inboxes", BM_FOLDER_ALL });
    nav_items_.push_back({ false, false, "", "__LOCAL_DRAFTS__", "Local Drafts", dlbl, BM_FOLDER_DRAFTS });
    for (const auto& acc : accounts_) {
        nav_items_.push_back({ false, true, acc.account_id, "", acc.email, Utf8ToW(acc.email.c_str()), BM_FOLDER_CUSTOM });
        auto it = folders_by_account_.find(acc.account_id);
        if (it != folders_by_account_.end() && !it->second.empty()) {
            for (const auto& f : it->second) {
                nav_items_.push_back({ false, false, acc.account_id, f.folder_id, f.display_name, Utf8ToW(f.display_name.c_str()), f.role });
            }
        } else {
            nav_items_.push_back({ false, false, acc.account_id, "INBOX", "INBOX", L"INBOX", BM_FOLDER_INBOX });
        }
    }

    auto reveal_style = LookupStyle(L"ButtonRevealStyle");
    auto accent_brush = MakeBrush(kAccents[std::clamp(accent_idx_, 0, kAccentCount - 1)].rgb);
    if (nav_active_pill_) nav_active_pill_.Background(accent_brush);

    for (size_t i = 0; i < nav_items_.size(); ++i) {
        const auto& item = nav_items_[i];
        if (item.is_account) {
            TextBlock hdr;
            hdr.Text(item.label);
            hdr.FontSize(12);
            hdr.FontWeight(FontWeights::SemiBold());
            hdr.Opacity(nav_collapsed_ ? 0.0 : 0.65);
            hdr.Visibility(nav_collapsed_ ? Visibility::Collapsed : Visibility::Visible);
            hdr.Margin(Thickness{ 16, 12, 12, 4 });
            hdr.TextWrapping(TextWrapping::NoWrap);
            hdr.TextTrimming(TextTrimming::CharacterEllipsis);
            nav_items_panel_.Children().Append(hdr);
            nav_account_headers_.push_back(hdr);
            continue;
        }

        Button btn;
        btn.Height(40);
        btn.HorizontalAlignment(HorizontalAlignment::Stretch);
        btn.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        btn.CornerRadius(CornerRadius{ 0, 0, 0, 0 });
        btn.BorderThickness(Thickness{ 1, 1, 1, 1 });
        btn.Padding(Thickness{ 0, 0, 0, 0 });
        if (reveal_style) btn.Style(reveal_style);

        StackPanel sp;
        sp.Orientation(Orientation::Horizontal);
        sp.VerticalAlignment(VerticalAlignment::Center);

        TextBlock icon;
        icon.FontFamily(FontFamily(L"Segoe MDL2 Assets"));
        icon.Text(GlyphForFolderRole(item.role));
        icon.FontSize(14.5);
        icon.Width(48);
        icon.TextAlignment(TextAlignment::Center);
        icon.VerticalAlignment(VerticalAlignment::Center);
        sp.Children().Append(icon);

        TextBlock lbl;
        lbl.Text(item.label);
        lbl.FontSize(13.5);
        lbl.VerticalAlignment(VerticalAlignment::Center);
        lbl.TextWrapping(TextWrapping::NoWrap);
        lbl.TextTrimming(TextTrimming::CharacterEllipsis);
        lbl.Visibility(nav_collapsed_ ? Visibility::Collapsed : Visibility::Visible);
        lbl.Opacity(nav_collapsed_ ? 0.0 : 1.0);
        sp.Children().Append(lbl);

        if (nav_collapsed_) ToolTipService::SetToolTip(btn, box_value(item.label));
        btn.Content(sp);

        NavItem captured = item;
        btn.Click([this, captured](auto const&, auto const&) {
            active_nav_ = captured;
            folder_title_tb_.Text(active_nav_.label);
            // Update selection IN-PLACE so the blue accent pill glides smoothly and Reveal hover never resets!
            UpdateNavSelection(true);
            RefreshMessageList();
        });
        nav_items_panel_.Children().Append(btn);
        nav_row_widgets_.push_back({ item, btn, icon, lbl });
    }

    UpdateNavSelection(false);
    // Align pill accurately once XAML completes the layout pass for newly built items
    PostUiTask([this]() { UpdateNavPillPosition(false); });

    // Update Compose From ComboBox options
    cb_comp_from_.Items().Clear();
    for (const auto& a : accounts_) {
        cb_comp_from_.Items().Append(box_value(Utf8ToW(a.email.c_str())));
    }
    if (!accounts_.empty()) cb_comp_from_.SelectedIndex(0);
}

void Fluent1App::RefreshAccountFoldersAsync(const std::string& account_id, bool refresh_remote) {
    if (!client_ || account_id.empty()) return;
    std::thread([this, account_id, refresh_remote]() {
        bm_folder_list_t* folders = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_list_folders(client_, account_id.c_str(), refresh_remote, nullptr, &folders, &err);
        std::vector<FolderEntry> entries;
        if (st == BM_OK && folders) {
            for (size_t i = 0; i < folders->count; ++i) {
                FolderEntry fe;
                fe.folder_id    = folders->items[i].folder_id ? folders->items[i].folder_id : "";
                fe.display_name = folders->items[i].display_name ? folders->items[i].display_name : fe.folder_id;
                fe.role         = folders->items[i].role;
                entries.push_back(std::move(fe));
            }
            bm_folder_list_free(folders);
        }
        bm_error_free(err);
        PostUiTask([this, account_id, st, refresh_remote, entries = std::move(entries)]() mutable {
            if (st != BM_OK || (entries.empty() && !refresh_remote)) return;
            folders_by_account_[account_id] = std::move(entries);
            RebuildNavList();
            status_sub_tb_.Text(L"Connected");
        });
    }).detach();
}

void Fluent1App::RefreshMessageList() {
    messages_.clear();
    updating_ui_ = true;
    msg_list_view_.Items().Clear();

    if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") {
        local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
        for (const auto& d : local_drafts_) {
            MsgEntry e;
            e.account_id = d.account_id;
            e.folder_id  = "__LOCAL_DRAFTS__";
            e.uid        = d.draft_id;
            e.from_email = d.format;
            e.from_name  = d.to.empty() ? "(No recipient)" : ("To: " + d.to);
            e.subject    = d.subject.empty() ? "(No Subject)" : d.subject;
            e.snippet    = d.body;
            e.date_ms    = d.updated_ms;
            e.flags      = BM_FLAG_SEEN | BM_FLAG_DRAFT;
            messages_.push_back(std::move(e));
        }
    } else if (client_ && !accounts_.empty()) {
        std::string q = WToUtf8(tb_search_.Text().c_str());
        bm_message_summary_list_t* list = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = active_nav_.is_unified
            ? bm_query_unified_messages(client_, BM_FOLDER_INBOX, q.empty() ? nullptr : q.c_str(), 0, 100, &list, &err)
            : bm_query_messages(client_, active_nav_.account_id.c_str(), active_nav_.folder_id.c_str(), q.empty() ? nullptr : q.c_str(), 0, 100, &list, &err);
        bm_error_free(err);
        if (st == BM_OK && list) {
            for (size_t i = 0; i < list->count; ++i) {
                const auto& m = list->items[i];
                bool unread  = (m.flags & BM_FLAG_SEEN) == 0;
                bool starred = (m.flags & BM_FLAG_FLAGGED) != 0;
                if (filter_ == FilterKind::Unread  && !unread) continue;
                if (filter_ == FilterKind::Starred && !starred) continue;

                MsgEntry e;
                e.account_id = (m.account_id && m.account_id[0]) ? m.account_id : active_nav_.account_id;
                e.folder_id  = (m.folder_id && m.folder_id[0]) ? m.folder_id : active_nav_.folder_id;
                e.uid        = m.message_uid ? m.message_uid : "";
                e.from_email = m.from.email ? m.from.email : "";
                e.from_name  = (m.from.display_name && m.from.display_name[0]) ? m.from.display_name : e.from_email;
                e.subject    = (m.subject && m.subject[0]) ? m.subject : "(no subject)";
                e.snippet    = m.snippet ? m.snippet : "";
                e.message_id = m.message_id ? m.message_id : "";
                e.date_ms    = m.date_ms;
                e.flags      = m.flags;
                if (has_active_msg_ && active_msg_.account_id == e.account_id
                    && active_msg_.folder_id == e.folder_id && active_msg_.uid == e.uid) {
                    active_msg_.flags = e.flags;
                }
                messages_.push_back(std::move(e));
            }
            bm_message_summary_list_free(list);
        }
    }

    empty_list_tb_.Visibility(messages_.empty() ? Visibility::Visible : Visibility::Collapsed);
    empty_list_tb_.Text(accounts_.empty() ? L"No account connected yet" : L"No messages in this folder");

    auto item_reveal = LookupStyle(L"ListViewItemRevealStyle");
    auto accent_brush = MakeBrush(kAccents[std::clamp(accent_idx_, 0, kAccentCount - 1)].rgb);
    bool show_badge = active_nav_.is_unified && accounts_.size() > 1;
    int selected_idx = -1;

    for (size_t i = 0; i < messages_.size(); ++i) {
        const auto& m = messages_[i];
        bool unread  = (m.flags & BM_FLAG_SEEN) == 0;
        bool starred = (m.flags & BM_FLAG_FLAGGED) != 0;
        if (has_active_msg_ && active_msg_.account_id == m.account_id
            && active_msg_.folder_id == m.folder_id && active_msg_.uid == m.uid) {
            selected_idx = static_cast<int>(i);
        }

        ListViewItem lvi;
        if (item_reveal) lvi.Style(item_reveal);
        lvi.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        lvi.Padding(Thickness{ 0, 0, 0, 0 });
        lvi.MinHeight(72);

        Grid card;
        card.BorderThickness(Thickness{ 0, 0, 0, 1 });
        card.BorderBrush(MakeBrush(0x808080, 28));
        ColumnDefinition c_bar, c_body;
        c_bar.Width(GridLength{ 3.0, GridUnitType::Pixel });
        c_body.Width(GridLength{ 1.0, GridUnitType::Star });
        card.ColumnDefinitions().Append(c_bar);
        card.ColumnDefinitions().Append(c_body);

        // Windows 10 Mail 3px left Accent unread indicator bar
        Border unread_bar;
        unread_bar.Background(unread ? accent_brush : SolidColorBrush(Colors::Transparent()));
        Grid::SetColumn(unread_bar, 0);
        card.Children().Append(unread_bar);

        StackPanel body;
        body.Padding(Thickness{ 12, 9, 12, 9 });
        body.Spacing(2);

        // Row 1: Sender + Flag + Date
        Grid top_row;
        ColumnDefinition t0, t1, t2;
        t0.Width(GridLength{ 1.0, GridUnitType::Star });
        t1.Width(GridLengthHelper::Auto());
        t2.Width(GridLengthHelper::Auto());
        top_row.ColumnDefinitions().Append(t0);
        top_row.ColumnDefinitions().Append(t1);
        top_row.ColumnDefinitions().Append(t2);

        TextBlock tb_sender;
        tb_sender.Text(Utf8ToW(m.from_name.c_str()));
        tb_sender.FontSize(14);
        tb_sender.FontWeight(unread ? FontWeights::SemiBold() : FontWeights::Normal());
        tb_sender.TextTrimming(TextTrimming::CharacterEllipsis);
        Grid::SetColumn(tb_sender, 0);
        top_row.Children().Append(tb_sender);

        if (starred) {
            TextBlock star;
            star.FontFamily(FontFamily(L"Segoe MDL2 Assets"));
            star.Text(L"\uE735");
            star.FontSize(12);
            star.Foreground(MakeBrush(0xE0A800));
            star.Margin(Thickness{ 6, 0, 6, 0 });
            star.VerticalAlignment(VerticalAlignment::Center);
            Grid::SetColumn(star, 1);
            top_row.Children().Append(star);
        }

        TextBlock tb_date;
        tb_date.Text(FormatDateShort(m.date_ms));
        tb_date.FontSize(11.5);
        tb_date.Opacity(0.65);
        tb_date.VerticalAlignment(VerticalAlignment::Center);
        Grid::SetColumn(tb_date, 2);
        top_row.Children().Append(tb_date);

        body.Children().Append(top_row);

        // Row 2: Subject (Accent bold when unread!)
        TextBlock tb_subj;
        tb_subj.Text(Utf8ToW(m.subject.c_str()));
        tb_subj.FontSize(13);
        tb_subj.FontWeight(unread ? FontWeights::SemiBold() : FontWeights::Normal());
        if (unread) tb_subj.Foreground(accent_brush);
        tb_subj.TextTrimming(TextTrimming::CharacterEllipsis);
        body.Children().Append(tb_subj);

        // Row 3: Snippet
        TextBlock tb_snip;
        tb_snip.Text(Utf8ToW(m.snippet.c_str()));
        tb_snip.FontSize(12);
        tb_snip.Opacity(0.65);
        tb_snip.TextTrimming(TextTrimming::CharacterEllipsis);
        body.Children().Append(tb_snip);

        if (show_badge) {
            TextBlock tb_acc;
            tb_acc.Text(Utf8ToW(EmailForAccountId(m.account_id).c_str()));
            tb_acc.FontSize(11);
            tb_acc.Foreground(accent_brush);
            tb_acc.Opacity(0.85);
            body.Children().Append(tb_acc);
        }

        Grid::SetColumn(body, 1);
        card.Children().Append(body);
        lvi.Content(card);
        msg_list_view_.Items().Append(lvi);
    }

    if (selected_idx >= 0) msg_list_view_.SelectedIndex(selected_idx);
    updating_ui_ = false;
    UpdateActionBarState();
}

void Fluent1App::SyncCurrentViewAsync() {
    if (!client_ || accounts_.empty() || syncing_) return;
    syncing_ = true;
    sync_progress_.Visibility(Visibility::Visible);
    status_sub_tb_.Text(active_nav_.is_unified ? L"Syncing all inboxes..." : L"Syncing...");

    bool unified = active_nav_.is_unified;
    std::string target_folder = active_nav_.folder_id;
    std::vector<std::string> aids;
    if (unified) for (const auto& a : accounts_) aids.push_back(a.account_id);
    else aids.push_back(active_nav_.account_id);

    std::thread([this, unified, target_folder, aids = std::move(aids)]() {
        std::wstring first_err;
        for (const auto& aid : aids) {
            bm_error_t* err = nullptr;
            bm_status_t st = bm_sync_folder(client_, aid.c_str(), unified ? "INBOX" : target_folder.c_str(), 25, nullptr, nullptr, nullptr, &err);
            if (st != BM_OK && first_err.empty()) first_err = Utf8ToW(err ? err->message : "Sync failed");
            bm_error_free(err);
        }
        PostUiTask([this, first_err]() {
            syncing_ = false;
            sync_progress_.Visibility(Visibility::Collapsed);
            RefreshMessageList();
            if (!first_err.empty()) {
                status_sub_tb_.Text(L"Sync issue");
                ShowToast(L"Sync Warning", first_err);
            } else {
                status_sub_tb_.Text(L"Up to date");
            }
        });
    }).detach();
}

void Fluent1App::LoadAndShowMessage(const MsgEntry& msg) {
    if (!client_) return;
    bm_message_detail_t* detail = nullptr;
    bm_error_t* err = nullptr;
    if (bm_fetch_message(client_, msg.account_id.c_str(), msg.folder_id.c_str(), msg.uid.c_str(), nullptr, &detail, &err) != BM_OK || !detail) {
        ShowToast(L"Load Failed", Utf8ToW(err ? err->message : "Could not read message"));
        bm_error_free(err);
        return;
    }

    active_msg_ = msg;
    active_msg_.flags = detail->summary.flags;
    if (detail->summary.message_id) active_msg_.message_id = detail->summary.message_id;
    has_active_msg_ = true;

    if (detail->body_html && detail->body_html[0]) {
        active_is_plain_ = false;
        active_html_ = detail->body_html;
        active_plain_.clear();
    } else {
        active_is_plain_ = true;
        active_plain_ = (detail->body_plain && detail->body_plain[0]) ? detail->body_plain : "(empty message)";
        active_html_.clear();
    }
    html_renderer_.ClearInlineAssets();
    active_attachments_ = BurnMail::UiCommon::ExtractVisibleAttachments(detail);
    RebuildReadAttachmentsUi();
    std::vector<std::pair<std::string, std::string>> inline_parts;
    for (size_t i = 0; i < detail->attachment_count; ++i) {
        const auto& att = detail->attachments[i];
        if (att.part_id && att.part_id[0] && att.content_id && att.content_id[0]) {
            inline_parts.emplace_back(att.part_id, att.content_id);
        }
    }
    bm_message_detail_free(detail);

    uint64_t seq = msg_load_seq_.fetch_add(1, std::memory_order_acq_rel) + 1;
    if (!inline_parts.empty()) {
        auto alive = alive_;
        bm_client_t* cli = client_;
        std::thread([this, alive, cli, msg, seq, inline_parts = std::move(inline_parts)]() {
            auto assets = BurnMail::UiCommon::FetchInlineCidAttachments(cli, msg.account_id, msg.folder_id, msg.uid, inline_parts);
            if (!assets.empty() && alive->load(std::memory_order_acquire)) {
                PostUiTask([this, alive, seq, assets = std::move(assets)]() mutable {
                    if (!alive->load(std::memory_order_acquire) || msg_load_seq_.load(std::memory_order_acquire) != seq) return;
                    html_renderer_.SetInlineAssets(std::move(assets));
                    RenderActiveBody();
                });
            }
        }).detach();
    }

    std::wstring fname = Utf8ToW(active_msg_.from_name.empty() ? active_msg_.from_email.c_str() : active_msg_.from_name.c_str());
    read_subject_tb_.Text(Utf8ToW(active_msg_.subject.c_str()));
    read_avatar_tb_.Text(InitialsFor(active_msg_.from_name.empty() ? active_msg_.from_email : active_msg_.from_name));
    read_sender_tb_.Text(fname);
    read_email_tb_.Text(Utf8ToW(active_msg_.from_email.c_str()));
    read_date_tb_.Text(FormatDateFull(active_msg_.date_ms));
    inline_reply_lbl_.Text(L"Replying to " + fname + L" (Markdown enabled · Ctrl+Enter to send)");

    empty_reading_panel_.Visibility(Visibility::Collapsed);
    reading_content_grid_.Visibility(Visibility::Visible);
    body_scroller_.ChangeView(nullptr, 0.0, nullptr, true);

    std::string html = active_html_;
    if (active_is_plain_) {
        html = "<html><body style='background:#ffffff;color:#1b1b1b;font-family:Segoe UI,Microsoft YaHei;font-size:14.5px;line-height:1.65;margin:0'>"
             + EscapeHtml(active_plain_) + "</body></html>";
    }
    float vp_w = std::max(280.0f, static_cast<float>(reading_pane_bg_.ActualWidth()) - 86.0f);
    html_renderer_.LoadHtml(html, vp_w);
    RenderActiveBody();
    UpdateActionBarState();
    AnimateEntrance(reading_content_grid_);
}

void Fluent1App::ApplyHtmlSelection(const HtmlRendererD2D::TextSelection& sel) {
    html_selected_text_ = sel.text;
    if (!body_selection_canvas_) return;
    body_selection_canvas_.Children().Clear();
    if (sel.rects.empty()) return;
    auto brush = MakeBrush(0x0078D4, 74);
    for (const auto& r : sel.rects) {
        winrt::Windows::UI::Xaml::Shapes::Rectangle rect;
        rect.Width(std::max(1.0f, r.width));
        rect.Height(std::max(1.0f, r.height));
        rect.Fill(brush);
        rect.IsHitTestVisible(false);
        Canvas::SetLeft(rect, r.x);
        Canvas::SetTop(rect, r.y);
        body_selection_canvas_.Children().Append(rect);
    }
}

void Fluent1App::ClearHtmlSelection() {
    html_selected_text_.clear();
    if (body_selection_canvas_) body_selection_canvas_.Children().Clear();
}

void Fluent1App::RenderActiveBody() {
    if (!html_renderer_.HasDocument()) return;
    float vp_w = std::max(280.0f, static_cast<float>(reading_pane_bg_.ActualWidth()) - 86.0f);
    WriteableBitmap wb{ nullptr };
    float lw = 0.0f, lh = 0.0f;
    if (html_renderer_.RenderToBitmap(vp_w, dpi_scale_, wb, lw, lh)) {
        body_image_.Source(wb);
        body_image_.Width(lw);
        body_image_.Height(lh);
        if (body_selection_canvas_) {
            body_selection_canvas_.Width(lw);
            body_selection_canvas_.Height(lh);
        }
        ClearHtmlSelection();
    }
}

void Fluent1App::RebuildReadAttachmentsUi() {
    read_att_panel_.Children().Clear();
    if (active_attachments_.empty()) {
        read_att_bar_.Visibility(Visibility::Collapsed);
        return;
    }
    read_att_bar_.Visibility(Visibility::Visible);
    auto reveal = LookupStyle(L"ButtonRevealStyle");
    for (const auto& att : active_attachments_) {
        Button chip;
        chip.Height(30);
        chip.Padding(Thickness{ 10, 0, 10, 0 });
        chip.CornerRadius(CornerRadius{ 0, 0, 0, 0 });
        chip.BorderThickness(Thickness{ 1, 1, 1, 1 });
        if (reveal) chip.Style(reveal);
        std::string lbl = att.filename + " (" + BurnMail::UiCommon::FormatByteSize(att.size_bytes) + ")";
        chip.Content(box_value(Utf8ToW(lbl.c_str())));
        ToolTipService::SetToolTip(chip, box_value(L"Click to download and save"));
        auto att_copy = att;
        chip.Click([this, att_copy](auto const&, auto const&) {
            DownloadAndSaveAttachment(att_copy);
        });
        read_att_panel_.Children().Append(chip);
    }
}

void Fluent1App::DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att) {
    if (!client_ || !has_active_msg_) return;
    std::string dest = BurnMail::UiCommon::PickSaveAttachmentPathWin(hwnd_, att.filename);
    if (dest.empty()) return;

    status_sub_tb_.Text(L"Downloading " + Utf8ToW(att.filename.c_str()) + L"...");
    auto alive = alive_;
    bm_client_t* cli = client_;
    MsgEntry msg = active_msg_;
    std::thread([this, alive, cli, msg, att, dest]() {
        uint8_t* bytes = nullptr;
        size_t len = 0;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_fetch_attachment(
            cli, msg.account_id.c_str(), msg.folder_id.c_str(), msg.uid.c_str(),
            att.part_id.c_str(), nullptr, &bytes, &len, &err);
        std::string err_msg;
        bool ok = false;
        if (st == BM_OK) {
            ok = BurnMail::UiCommon::WriteBytesToFile(dest, bytes, len, err_msg);
        } else {
            err_msg = (err && err->message) ? err->message : "Attachment download failed";
        }
        if (bytes) bm_bytes_free(bytes);
        bm_error_free(err);
        if (!alive->load(std::memory_order_acquire)) return;
        PostUiTask([this, alive, ok, att, err_msg]() {
            if (!alive->load(std::memory_order_acquire)) return;
            if (ok) {
                status_sub_tb_.Text(L"Attachment saved");
                ShowToast(L"Attachment Saved", Utf8ToW(att.filename.c_str()));
            } else {
                status_sub_tb_.Text(L"Download failed");
                ShowToast(L"Attachment Error", Utf8ToW(err_msg.c_str()));
            }
        });
    }).detach();
}

void Fluent1App::PickComposeAttachments() {
    auto paths = BurnMail::UiCommon::PickFilesToAttachWin(hwnd_);
    if (paths.empty()) return;
    for (const auto& p : paths) {
        BurnMail::UiCommon::DraftAttachment da;
        std::string err;
        if (BurnMail::UiCommon::ReadFileToDraftAttachment(p, da, err)) {
            compose_attachments_.push_back(std::move(da));
        } else {
            ShowToast(L"Cannot Attach File", Utf8ToW(err.c_str()));
        }
    }
    RebuildComposeAttachmentsUi();
}

void Fluent1App::RebuildComposeAttachmentsUi() {
    comp_att_panel_.Children().Clear();
    if (compose_attachments_.empty()) {
        comp_att_bar_.Visibility(Visibility::Collapsed);
        return;
    }
    comp_att_bar_.Visibility(Visibility::Visible);
    auto reveal = LookupStyle(L"ButtonRevealStyle");
    for (size_t i = 0; i < compose_attachments_.size(); ++i) {
        const auto& da = compose_attachments_[i];
        Button chip;
        chip.Height(28);
        chip.Padding(Thickness{ 10, 0, 10, 0 });
        chip.CornerRadius(CornerRadius{ 0, 0, 0, 0 });
        chip.BorderThickness(Thickness{ 1, 1, 1, 1 });
        if (reveal) chip.Style(reveal);
        std::string lbl = da.filename + " (" + BurnMail::UiCommon::FormatByteSize(da.bytes.size()) + ")  \xC3\x97";
        chip.Content(box_value(Utf8ToW(lbl.c_str())));
        ToolTipService::SetToolTip(chip, box_value(L"Click to remove attachment"));
        chip.Click([this, idx = i](auto const&, auto const&) {
            if (idx < compose_attachments_.size()) {
                compose_attachments_.erase(compose_attachments_.begin() + static_cast<ptrdiff_t>(idx));
                RebuildComposeAttachmentsUi();
            }
        });
        comp_att_panel_.Children().Append(chip);
    }
}

void Fluent1App::UpdateActionBarState() {
    btn_act_reply_.IsEnabled(has_active_msg_);
    btn_act_read_.IsEnabled(has_active_msg_);
    btn_act_flag_.IsEnabled(has_active_msg_);

    bool seen    = has_active_msg_ && (active_msg_.flags & BM_FLAG_SEEN) != 0;
    bool starred = has_active_msg_ && (active_msg_.flags & BM_FLAG_FLAGGED) != 0;
    glyph_act_read_.Text(seen ? L"\uE715" : L"\uE8C3");
    lbl_act_read_.Text(seen ? L"Mark unread" : L"Mark read");
    glyph_act_flag_.Text(starred ? L"\uE735" : L"\uE734");
    lbl_act_flag_.Text(starred ? L"Unflag" : L"Flag");
}

void Fluent1App::ToggleMessageFlag(const MsgEntry& msg, uint32_t flag) {
    if (!client_) return;
    bool has_it = (msg.flags & flag) != 0;
    status_sub_tb_.Text(L"Updating...");
    std::thread([this, msg, add_f = has_it ? 0u : flag, rem_f = has_it ? flag : 0u]() {
        const char* uid_ptr = msg.uid.c_str();
        bm_error_t* err = nullptr;
        bm_status_t st = bm_set_message_flags(client_, msg.account_id.c_str(), msg.folder_id.c_str(),
                                              &uid_ptr, 1, add_f, rem_f, nullptr, &err);
        std::wstring em = (st != BM_OK && err) ? Utf8ToW(err->message) : L"";
        bm_error_free(err);
        PostUiTask([this, st, em]() {
            if (st == BM_OK) { status_sub_tb_.Text(L"Updated"); RefreshMessageList(); }
            else { status_sub_tb_.Text(L"Update failed"); ShowToast(L"Flag Error", em); }
        });
    }).detach();
}

void Fluent1App::OpenCompose(bool open) {
    if (open && accounts_.empty()) {
        ShowToast(L"No Account", L"Add an account in Settings first.");
        SetSettingsOpen(true);
        return;
    }
    compose_open_ = open;
    compose_preview_ = false;
    compose_grid_.Visibility(open ? Visibility::Visible : Visibility::Collapsed);
    if (open) {
        active_draft_id_.clear();
        OpenInlineReply(false);
        tb_comp_to_.Text(L"");
        tb_comp_subj_.Text(L"");
        tb_comp_body_.Text(L"");
        compose_attachments_.clear();
        RebuildComposeAttachmentsUi();
        tb_comp_body_.Visibility(Visibility::Visible);
        root_grid_.FindName(L"PreviewBorder").as<Border>().Visibility(Visibility::Collapsed);
        tb_comp_to_.Focus(FocusState::Programmatic);
    }
}

void Fluent1App::SaveCurrentDraft() {
    if (!client_) return;
    BurnMail::UiCommon::LocalDraft d;
    d.draft_id = active_draft_id_;
    if (!accounts_.empty()) {
        int fi = std::max(0, cb_comp_from_.SelectedIndex());
        d.account_id = accounts_[static_cast<size_t>(fi % static_cast<int>(accounts_.size()))].account_id;
    }
    d.to          = WToUtf8(tb_comp_to_.Text().c_str());
    d.subject     = WToUtf8(tb_comp_subj_.Text().c_str());
    d.body        = WToUtf8(tb_comp_body_.Text().c_str());
    d.format      = compose_markdown_ ? "markdown" : "plain";
    d.attachments = compose_attachments_;
    if (d.to.empty() && d.subject.empty() && d.body.empty() && d.attachments.empty()) {
        ShowToast(L"Empty Draft", L"Write something before saving.");
        return;
    }
    std::string err;
    std::string id = BurnMail::UiCommon::SaveLocalDraft(client_, d, &err);
    if (!id.empty()) {
        active_draft_id_ = id;
        RebuildNavList();
        if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
        ShowToast(L"Draft Saved", L"Saved offline in local SQLite.");
    } else {
        ShowToast(L"Save Failed", Utf8ToW(err.c_str()));
    }
}

void Fluent1App::OpenLocalDraftInCompose(const std::string& draft_id) {
    if (!client_) return;
    BurnMail::UiCommon::LocalDraft d;
    if (!BurnMail::UiCommon::LoadLocalDraft(client_, draft_id, d)) {
        ShowToast(L"Draft Missing", L"Could not load draft.");
        return;
    }
    active_draft_id_ = d.draft_id;
    compose_open_    = true;
    compose_preview_ = false;
    compose_grid_.Visibility(Visibility::Visible);
    OpenInlineReply(false);
    tb_comp_to_.Text(Utf8ToW(d.to.c_str()));
    tb_comp_subj_.Text(Utf8ToW(d.subject.c_str()));
    tb_comp_body_.Text(Utf8ToW(d.body.c_str()));
    compose_markdown_ = (d.format != "plain");
    btn_comp_md_.Content(box_value(compose_markdown_ ? L"Markdown: On" : L"Markdown: Off"));
    compose_attachments_ = std::move(d.attachments);
    RebuildComposeAttachmentsUi();
    tb_comp_body_.Visibility(Visibility::Visible);
    root_grid_.FindName(L"PreviewBorder").as<Border>().Visibility(Visibility::Collapsed);
    tb_comp_body_.Focus(FocusState::Programmatic);
}

void Fluent1App::OpenInlineReply(bool open) {
    inline_reply_open_ = open;
    inline_reply_card_.Visibility(open ? Visibility::Visible : Visibility::Collapsed);
    if (open) {
        tb_inline_reply_.Text(L"");
        tb_inline_reply_.Focus(FocusState::Programmatic);
    }
}

void Fluent1App::UpdateComposePreview() {
    std::string body = WToUtf8(tb_comp_body_.Text().c_str());
    if (body.empty()) body = "*Nothing to preview yet...*";
    std::string html;
    std::unordered_map<std::string, std::vector<uint8_t>> assets;
    bool is_typst = (body.rfind("#import", 0) == 0 || body.rfind("#include", 0) == 0 ||
                     body.rfind("#set ", 0) == 0 || body.rfind("#show ", 0) == 0 || body.rfind("// typst", 0) == 0);
    if (compose_markdown_) {
        bm_compiled_markdown_t* res = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = BM_ERR_INTERNAL;
        if (is_typst) {
            bm_typst_options_t topts{};
            topts.struct_size = sizeof(topts);
            topts.flags       = BM_TYPST_DEFAULT;
            st = bm_typst_compile(body.data(), body.size(), &topts, &res, &err);
        } else {
            BurnMail::WinCommon::WinMathRenderConfig math_cfg{ false, 14.5f };
            bm_markdown_options_t opts{};
            opts.struct_size    = sizeof(opts);
            opts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS;
            opts.math_renderer  = &BurnMail::WinCommon::RenderLatexToPngWin;
            opts.math_user_data = &math_cfg;
            st = bm_markdown_compile(body.data(), body.size(), &opts, &res, &err);
        }
        if (st == BM_OK && res && res->html) {
            html = res->html;
            for (size_t i = 0; i < res->inline_asset_count; ++i) {
                const auto& a = res->inline_assets[i];
                if (a.content_id && a.data && a.data_len > 0) {
                    assets[a.content_id] = std::vector<uint8_t>(a.data, a.data + a.data_len);
                }
            }
        }
        bm_error_free(err);
        bm_compiled_markdown_free(res);
    } else {
        html = "<html><body style='background:#ffffff;color:#1b1b1b;font-family:Segoe UI,Microsoft YaHei;font-size:14.5px;line-height:1.65;margin:0'>"
             + EscapeHtml(body) + "</body></html>";
    }
    float vp_w = std::max(280.0f, static_cast<float>(reading_pane_bg_.ActualWidth()) - 86.0f);
    preview_renderer_.SetInlineAssets(std::move(assets));
    preview_renderer_.LoadHtml(html, vp_w);
    WriteableBitmap wb{ nullptr };
    float lw = 0.0f, lh = 0.0f;
    if (preview_renderer_.RenderToBitmap(vp_w, dpi_scale_, wb, lw, lh)) {
        preview_image_.Source(wb);
        preview_image_.Width(lw);
        preview_image_.Height(lh);
    }
}

void Fluent1App::ScheduleComposeLspSync() {
    if (!compose_open_ || !compose_markdown_) return;
    std::string body = WToUtf8(tb_comp_body_.Text().c_str());
    bool is_typst = (body.rfind("#import", 0) == 0 || body.rfind("#include", 0) == 0 ||
                     body.rfind("#set ", 0) == 0 || body.rfind("#show ", 0) == 0 || body.rfind("// typst", 0) == 0);
    std::string lang = is_typst ? "typst" : "markdown";
    uint64_t seq = lsp_seq_.fetch_add(1, std::memory_order_acq_rel) + 1;
    std::thread([this, lang, body, seq]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(280));
        if (lsp_seq_.load(std::memory_order_acquire) != seq) return;
        auto snap = lsp_.SyncAndDiagnose(lang, body);
        std::wstring msg = Utf8ToW(BurnMail::UiCommon::EditorLspController::FormatStatusLine(snap).c_str());
        PostUiTask([this, seq, msg = std::move(msg)]() {
            if (lsp_seq_.load(std::memory_order_acquire) != seq || !compose_open_) return;
            status_sub_tb_.Text(msg);
        });
    }).detach();
}

void Fluent1App::TriggerComposeCompletion() {
    if (!compose_open_ || !compose_markdown_) return;
    std::wstring wfull(tb_comp_body_.Text().c_str());
    int32_t sel_start = tb_comp_body_.SelectionStart();
    size_t wpos = std::min<size_t>(static_cast<size_t>(std::max(0, sel_start)), wfull.size());
    std::string pre_utf8 = WToUtf8(wfull.substr(0, wpos).c_str());
    std::string full_utf8 = WToUtf8(wfull.c_str());
    bool is_typst = (full_utf8.rfind("#import", 0) == 0 || full_utf8.rfind("#include", 0) == 0 ||
                     full_utf8.rfind("#set ", 0) == 0 || full_utf8.rfind("#show ", 0) == 0 || full_utf8.rfind("// typst", 0) == 0);
    std::string lang = is_typst ? "typst" : "markdown";

    std::thread([this, lang, full_utf8, cursor_bytes = pre_utf8.size()]() {
        auto items = lsp_.Complete(lang, full_utf8, cursor_bytes);
        if (items.empty()) return;
        PostUiTask([this, items = std::move(items)]() {
            if (!compose_open_) return;
            MenuFlyout flyout;
            for (size_t i = 0; i < std::min<size_t>(items.size(), 12); ++i) {
                const auto& ci = items[i];
                MenuFlyoutItem mi;
                std::string lbl = ci.detail.empty() ? ci.label : (ci.label + "   — " + ci.detail);
                mi.Text(Utf8ToW(lbl.c_str()));
                std::string ins = ci.insert_text;
                mi.Click([this, ins](auto const&, auto const&) {
                    std::wstring wf(tb_comp_body_.Text().c_str());
                    size_t pos = std::min<size_t>(static_cast<size_t>(std::max(0, tb_comp_body_.SelectionStart())), wf.size());
                    std::string pre = WToUtf8(wf.substr(0, pos).c_str());
                    size_t tok_start = pre.size();
                    BurnMail::UiCommon::ExtractTokenPrefix(pre, pre.size(), &tok_start);
                    std::wstring wtok = Utf8ToW(pre.substr(tok_start).c_str());
                    size_t repl_start = (pos >= wtok.size()) ? (pos - wtok.size()) : 0;
                    std::wstring wins = Utf8ToW(ins.c_str());
                    std::wstring next = wf.substr(0, repl_start) + wins + wf.substr(pos);
                    tb_comp_body_.Text(next);
                    tb_comp_body_.SelectionStart(static_cast<int32_t>(repl_start + wins.size()));
                });
                flyout.Items().Append(mi);
            }
            flyout.ShowAt(tb_comp_body_);
        });
    }).detach();
}

void Fluent1App::SendMailAsync(
    const std::string& from_account_id,
    const std::string& to,
    const std::string& subject,
    const std::string& body,
    const std::string& in_reply_to,
    bool is_inline,
    bool compile_markdown
) {
    if (!client_ || from_account_id.empty()) return;
    if (to.empty()) {
        ShowToast(L"Missing Recipient", L"Enter a recipient email address.");
        return;
    }
    sending_ = true;
    status_sub_tb_.Text(L"Sending...");
    btn_comp_send_.Content(box_value(L"Sending..."));

    auto user_atts = is_inline ? std::vector<BurnMail::UiCommon::DraftAttachment>{} : compose_attachments_;
    std::thread([this, from_account_id, to, subject, body, in_reply_to, is_inline, compile_markdown, user_atts = std::move(user_atts)]() {
        bm_compiled_markdown_t* compiled = nullptr;
        std::vector<bm_attachment_input_t> all_atts;
        if (compile_markdown) {
            bool is_typst = (body.rfind("#import", 0) == 0 || body.rfind("#include", 0) == 0 ||
                             body.rfind("#set ", 0) == 0 || body.rfind("#show ", 0) == 0 || body.rfind("// typst", 0) == 0);
            bm_error_t* merr = nullptr;
            bm_status_t cst = BM_ERR_INTERNAL;
            if (is_typst) {
                bm_typst_options_t topts{};
                topts.struct_size = sizeof(topts);
                topts.flags       = BM_TYPST_DEFAULT;
                cst = bm_typst_compile(body.data(), body.size(), &topts, &compiled, &merr);
            } else {
                BurnMail::WinCommon::WinMathRenderConfig math_cfg{ false, 14.5f };
                bm_markdown_options_t mopts{};
                mopts.struct_size    = sizeof(mopts);
                mopts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS;
                mopts.math_renderer  = &BurnMail::WinCommon::RenderLatexToPngWin;
                mopts.math_user_data = &math_cfg;
                cst = bm_markdown_compile(body.data(), body.size(), &mopts, &compiled, &merr);
            }
            if (cst == BM_OK && compiled) {
                for (size_t i = 0; i < compiled->inline_asset_count; ++i) {
                    const auto& a = compiled->inline_assets[i];
                    all_atts.push_back({ a.filename, a.mime_type, a.data, a.data_len, a.content_id, true });
                }
            }
            bm_error_free(merr);
        }
        for (const auto& ua : user_atts) {
            all_atts.push_back({
                ua.filename.c_str(),
                ua.mime_type.c_str(),
                ua.bytes.empty() ? nullptr : ua.bytes.data(),
                ua.bytes.size(),
                nullptr,
                false
            });
        }

        bm_address_t to_addr{ nullptr, to.c_str() };
        bm_draft_t draft{};
        draft.struct_size = sizeof(draft);
        draft.to          = &to_addr;
        draft.to_count    = 1;
        draft.subject     = subject.c_str();
        draft.body_plain  = (compiled && compiled->plain_text) ? compiled->plain_text : body.c_str();
        if (compiled && compiled->html) draft.body_html = compiled->html;
        if (!all_atts.empty()) { draft.attachments = all_atts.data(); draft.attachment_count = all_atts.size(); }
        if (!in_reply_to.empty()) { draft.in_reply_to = in_reply_to.c_str(); draft.references = in_reply_to.c_str(); }

        bm_error_t* err = nullptr;
        bm_status_t st = bm_send_message(client_, from_account_id.c_str(), &draft, nullptr, &err);
        std::wstring em = (st != BM_OK && err) ? Utf8ToW(err->message) : L"";
        bm_error_free(err);
        bm_compiled_markdown_free(compiled);

        PostUiTask([this, st, em, is_inline]() {
            sending_ = false;
            btn_comp_send_.Content(box_value(L"Send"));
            if (st == BM_OK) {
                status_sub_tb_.Text(L"Sent");
                if (is_inline) OpenInlineReply(false);
                else {
                    if (!active_draft_id_.empty() && client_) {
                        BurnMail::UiCommon::DeleteLocalDraft(client_, active_draft_id_);
                        active_draft_id_.clear();
                        RebuildNavList();
                        if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
                    }
                    compose_attachments_.clear();
                    RebuildComposeAttachmentsUi();
                    OpenCompose(false);
                }
                ShowToast(L"Message Sent", L"Delivered via SMTP.");
            } else {
                status_sub_tb_.Text(L"Send failed");
                ShowToast(L"Send Failed", em);
            }
        });
    }).detach();
}

void Fluent1App::OnKeyAccelerator(WPARAM vk) {
    bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (vk == VK_ESCAPE) {
        if (settings_open_) SetSettingsOpen(false);
        else if (inline_reply_open_) OpenInlineReply(false);
        else if (compose_open_) OpenCompose(false);
        return;
    }
    if (vk == VK_F5) { SyncCurrentViewAsync(); return; }
    if (ctrl && vk == 'N') { OpenCompose(true); return; }
    if (ctrl && vk == 'F') { tb_search_.Focus(FocusState::Programmatic); return; }
    if (ctrl && vk == 'R') { if (has_active_msg_) OpenInlineReply(true); return; }
    if (ctrl && vk == 'Q') { if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_SEEN); return; }
    if (ctrl && vk == VK_SPACE && compose_open_) { TriggerComposeCompletion(); return; }
    if (ctrl && vk == VK_RETURN && !sending_) {
        if (compose_open_ && !accounts_.empty()) {
            int from_i = std::max(0, cb_comp_from_.SelectedIndex());
            const auto& from = accounts_[static_cast<size_t>(from_i % static_cast<int>(accounts_.size()))];
            SendMailAsync(from.account_id, WToUtf8(tb_comp_to_.Text().c_str()),
                          WToUtf8(tb_comp_subj_.Text().c_str()), WToUtf8(tb_comp_body_.Text().c_str()),
                          "", false, compose_markdown_);
        } else if (inline_reply_open_ && has_active_msg_) {
            std::string subj = active_msg_.subject;
            if (subj.rfind("Re:", 0) != 0 && subj.rfind("RE:", 0) != 0) subj = "Re: " + subj;
            SendMailAsync(active_msg_.account_id, active_msg_.from_email, subj,
                          WToUtf8(tb_inline_reply_.Text().c_str()), active_msg_.message_id, true, true);
        }
    }
}

void Fluent1App::SaveSettingsToRegistry() const {
    DWORD dm = dark_mode_ ? 1 : 0;
    DWORD ac = acrylic_enabled_ ? 1 : 0;
    DWORD ai = static_cast<DWORD>(accent_idx_);
    DWORD nw = static_cast<DWORD>(nav_width_ + 0.5);
    DWORD lw = static_cast<DWORD>(list_width_ + 0.5);
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"DarkMode",  REG_DWORD, &dm, sizeof(dm));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"Acrylic",   REG_DWORD, &ac, sizeof(ac));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"AccentIdx", REG_DWORD, &ai, sizeof(ai));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"NavWidth",  REG_DWORD, &nw, sizeof(nw));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"ListWidth", REG_DWORD, &lw, sizeof(lw));
}

void Fluent1App::LoadSettingsFromRegistry() {
    DWORD val = 0, cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"DarkMode", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS)
        dark_mode_ = (val != 0);
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"Acrylic", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS)
        acrylic_enabled_ = (val != 0);
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"AccentIdx", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val < static_cast<DWORD>(kAccentCount))
        accent_idx_ = static_cast<int>(val);
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"NavWidth", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val >= 180 && val <= 380)
        nav_width_ = static_cast<double>(val);
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent1", L"ListWidth", RRF_RT_REG_DWORD, nullptr, &val, &cb) == ERROR_SUCCESS
        && val >= 240 && val <= 520)
        list_width_ = static_cast<double>(val);
}

} // namespace BurnMail::Fluent1
