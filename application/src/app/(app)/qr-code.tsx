
import { useLocalSearchParams } from 'expo-router';
import { useState } from 'react';
import {
  ActivityIndicator,
  Pressable,
  ScrollView,
  StyleSheet,
  View,
  useWindowDimensions,
} from 'react-native';
import QRCode from 'react-native-qrcode-svg';
import {
  SafeAreaView,
  useSafeAreaInsets,
} from 'react-native-safe-area-context';

import { Button } from '@/components/button';
import { ScreenTransition } from '@/components/screen-transition';
import { ThemedText } from '@/components/themed-text';
import { ThemedView } from '@/components/themed-view';
import {
  BottomTabInset,
  Spacing,
  TopTabInset,
} from '@/constants/theme';
import { useHouses } from '@/hooks/use-houses';
import { useRotatingQRCode } from '@/hooks/use-rotating-qr-code';
import { useTheme } from '@/hooks/use-theme';

const MOBILE_BREAKPOINT = 768;
const MAX_DESKTOP_QR_WIDTH = 400;
const MAX_DESKTOP_CONTENT_WIDTH = 600;

export default function QRCodeScreen() {
  const { houseId: requestedHouseId } =
    useLocalSearchParams<{ houseId?: string }>();

  const {
    houses,
    loading: housesLoading,
    error: housesError,
    reload: reloadHouses,
  } = useHouses();

  const theme = useTheme();

  const { width: windowWidth } = useWindowDimensions();
  const insets = useSafeAreaInsets();

  const isMobile = windowWidth < MOBILE_BREAKPOINT;

  const [selection, setSelection] = useState<{
    requestedId?: string;
    selectedId?: string;
  }>({});

  const [expanded, setExpanded] = useState(false);

  // Calculate available screen width directly.
  // No dependency on the parent container's onLayout.
  const availableWidth = Math.max(
    1,
    windowWidth - insets.left - insets.right
  );

  const qrTotalWidth = Math.floor(
    isMobile
      ? availableWidth
      : Math.min(MAX_DESKTOP_QR_WIDTH, availableWidth)
  );

  // Approximately 5% white border on each side.
  const qrQuietZone = Math.ceil(qrTotalWidth * 0.05);

  const qrSize = Math.max(
    1,
    qrTotalWidth - 2 * qrQuietZone
  );

  const selectedHouseId =
    selection.requestedId === requestedHouseId
      ? selection.selectedId ??
      requestedHouseId ??
      houses[0]?.id
      : requestedHouseId ?? houses[0]?.id;

  const selectedHouse = houses.find(
    (item) => item.id === selectedHouseId
  );

  const house = requestedHouseId
    ? selectedHouse
    : selectedHouse ?? houses[0];

  const {
    code,
    seconds,
    error,
    loading,
    refresh,
    confirmation,
    confirmationError,
    retryConfirmation,
    returnToCode,
  } = useRotatingQRCode(house?.id);

  return (
    <ThemedView style={styles.page}>
      <SafeAreaView
        style={styles.safeArea}
        edges={['top', 'left', 'right']}
      >
        <ScreenTransition>
          {confirmation && house ? (
            <ScrollView
              contentContainerStyle={[
                styles.container,
                styles.success,
              ]}
            >
              <View
                style={[
                  styles.successBadge,
                  {
                    backgroundColor:
                      theme.successBackground,
                  },
                ]}
                accessible={false}
              >
                <ThemedText
                  style={[
                    styles.checkmark,
                    { color: theme.success },
                  ]}
                >
                  ✓
                </ThemedText>
              </View>

              <View
                accessibilityLiveRegion="polite"
                accessibilityRole="alert"
                style={styles.successCopy}
              >
                <ThemedText
                  type="title"
                  style={styles.centered}
                >
                  Access granted
                </ThemedText>

                <ThemedText
                  type="subtitle"
                  style={styles.centered}
                >
                  {house.name}
                </ThemedText>

                <ThemedText
                  themeColor="textSecondary"
                  style={styles.centered}
                >
                  {house.address}
                </ThemedText>

                <ThemedText
                  type="small"
                  themeColor="textSecondary"
                  style={styles.centered}
                >
                  Scan confirmed at{' '}
                  {new Date(
                    confirmation.occurredAt
                  ).toLocaleTimeString()}
                </ThemedText>
              </View>

              <Button
                title="Back to QR code"
                onPress={returnToCode}
              />
            </ScrollView>
          ) : (
            <ScrollView
              style={styles.scrollView}
              contentContainerStyle={[
                styles.container,
                styles.qrContainer,
                isMobile && styles.mobileContainer,
              ]}
            >
              <ThemedText
                type="title"
                style={styles.centered}
              >
                QR CODE
              </ThemedText>

              {housesLoading ? (
                <ActivityIndicator
                  accessibilityLabel="Loading houses"
                />
              ) : housesError ? (
                <View
                  style={[
                    styles.successCopy,
                    isMobile && styles.mobileControls,
                  ]}
                >
                  <ThemedText accessibilityRole="alert">
                    {housesError}
                  </ThemedText>

                  <Button
                    title="Retry houses"
                    onPress={reloadHouses}
                  />
                </View>
              ) : house ? (
                <>
                  {/* House selector */}
                  <View
                    style={[
                      styles.selector,
                      isMobile && styles.mobileControls,
                    ]}
                  >
                    <ThemedText type="smallBold">
                      SELECT HOUSE
                    </ThemedText>

                    <Pressable
                      accessibilityRole="button"
                      accessibilityLabel={
                        `Select house. Current house: ${house.name}`
                      }
                      accessibilityState={{ expanded }}
                      onPress={() =>
                        setExpanded(!expanded)
                      }
                      onAccessibilityEscape={() =>
                        setExpanded(false)
                      }
                      style={[
                        styles.selectButton,
                        {
                          backgroundColor:
                            theme.backgroundElement,
                        },
                      ]}
                    >
                      <View style={styles.houseLabel}>
                        <ThemedText type="smallBold">
                          {house.name}
                        </ThemedText>

                        <ThemedText
                          type="small"
                          themeColor="textSecondary"
                        >
                          {house.address}
                        </ThemedText>
                      </View>

                      <ThemedText type="smallBold">
                        {expanded
                          ? 'Close ▴'
                          : 'Change ▾'}
                      </ThemedText>
                    </Pressable>

                    {expanded && (
                      <ThemedView
                        type="backgroundElement"
                        style={styles.options}
                      >
                        {houses.map((item) => (
                          <Pressable
                            key={item.id}
                            accessibilityRole="button"
                            accessibilityState={{
                              selected:
                                item.id === house.id,
                            }}
                            accessibilityLabel={
                              `${item.name}, ${item.address}`
                            }
                            onPress={() => {
                              setSelection({
                                requestedId:
                                  requestedHouseId,
                                selectedId: item.id,
                              });

                              setExpanded(false);
                            }}
                            style={[
                              styles.option,
                              item.id === house.id && {
                                backgroundColor:
                                  theme.backgroundSelected,
                              },
                            ]}
                          >
                            <View
                              style={styles.houseLabel}
                            >
                              <ThemedText
                                type="smallBold"
                              >
                                {item.name}
                              </ThemedText>

                              <ThemedText
                                type="small"
                                themeColor="textSecondary"
                              >
                                {item.address}
                              </ThemedText>
                            </View>

                            {item.id === house.id && (
                              <ThemedText>✓</ThemedText>
                            )}
                          </Pressable>
                        ))}
                      </ThemedView>
                    )}
                  </View>

                  {/* QR code card */}
                  <ThemedView
                    type="backgroundElement"
                    style={[
                      styles.card,
                      isMobile && styles.mobileCard,
                    ]}
                  >
                    <ThemedText
                      type="subtitle"
                      style={[
                        styles.centered,
                        styles.cardText,
                      ]}
                    >
                      {house.name}
                    </ThemedText>

                    {/* Explicitly sized QR display */}
                    <View
                      accessible={Boolean(code)}
                      accessibilityLabel={
                        code
                          ? `${code.isDemo
                            ? 'Demo QR code'
                            : 'QR code'
                          } for ${house.name}`
                          : undefined
                      }
                      style={[
                        styles.qrBackground,
                        {
                          width: qrTotalWidth,
                          height: qrTotalWidth,
                        },
                      ]}
                    >
                      {error ? (
                        <ThemedText
                          accessibilityRole="alert"
                          style={styles.error}
                        >
                          {error}
                        </ThemedText>
                      ) : code ? (
                        <QRCode
                          value={code.payload}
                          size={qrSize}
                          color="#000000"
                          backgroundColor="#FFFFFF"
                          quietZone={0}
                          ecl="M"
                        />
                      ) : (
                        <ActivityIndicator
                          color="#000000"
                        />
                      )}
                    </View>

                    {/* Credential countdown */}
                    {code && !error && (
                      <ThemedText
                        type="smallBold"
                        style={styles.countdown}
                      >
                        Refreshes in{' '}
                        {Math.floor(seconds / 60)
                          .toString()
                          .padStart(2, '0')}
                        :
                        {(seconds % 60)
                          .toString()
                          .padStart(2, '0')}
                      </ThemedText>
                    )}

                    {code && (
                      <ThemedText
                        type="small"
                        themeColor="textSecondary"
                        style={[
                          styles.centered,
                          styles.cardText,
                        ]}
                      >
                        {code.isDemo
                          ? 'Demo code — door unlocking is not connected.'
                          : 'Hold this code in front of the door camera.'}
                      </ThemedText>
                    )}
                  </ThemedView>

                  {/* Refresh QR code button */}
                  <View
                    style={
                      isMobile
                        ? styles.mobileControls
                        : undefined
                    }
                  >
                    <Button
                      title={
                        error
                          ? 'Retry QR code'
                          : 'Refresh QR code'
                      }
                      onPress={refresh}
                      loading={loading}
                    />
                  </View>

                  {/* Confirmation errors */}
                  {confirmationError && (
                    <View
                      style={[
                        styles.successCopy,
                        isMobile && styles.mobileControls,
                      ]}
                    >
                      <ThemedText
                        type="small"
                        accessibilityRole="alert"
                        style={styles.centered}
                      >
                        {confirmationError}
                      </ThemedText>

                      <Button
                        title="Retry confirmation"
                        variant="secondary"
                        onPress={retryConfirmation}
                      />
                    </View>
                  )}
                </>
              ) : (
                <ThemedText
                  themeColor="textSecondary"
                  style={[
                    styles.centered,
                    styles.cardText,
                  ]}
                >
                  {requestedHouseId
                    ? 'This house is no longer available.'
                    : 'No houses available.'}
                </ThemedText>
              )}
            </ScrollView>
          )}
        </ScreenTransition>
      </SafeAreaView>
    </ThemedView>
  );
}

const styles = StyleSheet.create({
  page: {
    flex: 1,
    width: '100%',
  },

  safeArea: {
    flex: 1,
    width: '100%',
    alignSelf: 'center',
  },

  scrollView: {
    flex: 1,
    width: '100%',
  },

  container: {
    paddingHorizontal: Spacing.four,
    paddingTop: TopTabInset + Spacing.four,
    paddingBottom: BottomTabInset + Spacing.four,
    gap: Spacing.four,
    width: '100%',
    maxWidth: 480,
    alignSelf: 'center',
  },

  qrContainer: {
    maxWidth: MAX_DESKTOP_CONTENT_WIDTH,
  },

  mobileContainer: {
    width: '100%',
    maxWidth: '100%',
    paddingHorizontal: 0,
  },

  mobileControls: {
    marginHorizontal: Spacing.four,
  },

  centered: {
    textAlign: 'center',
  },

  selector: {
    gap: Spacing.two,
  },

  selectButton: {
    flexDirection: 'row',
    alignItems: 'center',
    gap: Spacing.three,
    padding: Spacing.three,
    borderRadius: Spacing.three,
    minHeight: 64,
  },

  houseLabel: {
    flex: 1,
    gap: Spacing.one,
  },

  options: {
    borderRadius: Spacing.three,
    overflow: 'hidden',
  },

  option: {
    flexDirection: 'row',
    alignItems: 'center',
    gap: Spacing.two,
    padding: Spacing.three,
  },

  card: {
    width: '100%',
    alignItems: 'center',
    padding: Spacing.three,
    gap: Spacing.three,
    borderRadius: Spacing.four,
  },

  mobileCard: {
    width: '100%',
    paddingHorizontal: 0,
    borderRadius: 0,
  },

  cardText: {
    paddingHorizontal: Spacing.four,
  },

  qrBackground: {
    backgroundColor: '#FFFFFF',
    alignSelf: 'center',
    alignItems: 'center',
    justifyContent: 'center',
    flexShrink: 0,
  },

  success: {
    flexGrow: 1,
    justifyContent: 'center',
    paddingVertical: Spacing.six,
  },

  successCopy: {
    gap: Spacing.three,
  },

  successBadge: {
    width: 112,
    height: 112,
    borderRadius: 56,
    alignSelf: 'center',
    alignItems: 'center',
    justifyContent: 'center',
  },

  checkmark: {
    fontSize: 64,
    lineHeight: 80,
  },

  countdown: {
    fontVariant: ['tabular-nums'],
  },

  error: {
    color: '#000000',
    textAlign: 'center',
    padding: Spacing.three,
  },
});
