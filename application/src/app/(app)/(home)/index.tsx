import { router } from "expo-router";
import {
  ActivityIndicator,
  FlatList,
  Platform,
  StyleSheet,
  useWindowDimensions,
  View,
} from "react-native";
import { SafeAreaView } from "react-native-safe-area-context";

import { HouseCard } from "@/components/house-card";
import { ScreenTransition } from "@/components/screen-transition";
import { ThemedText } from "@/components/themed-text";
import { ThemedView } from "@/components/themed-view";
import {
  BottomTabInset,
  DesktopContentWidth,
  MaxContentWidth,
  PageTitleSize,
  Spacing,
  TopTabInset,
} from "@/constants/theme";
import { useHouses } from "@/hooks/use-houses";
import { useAuth } from "@/hooks/auth";
import { canManageHouses } from "@/services/houses";
import { Button } from "@/components/button";
import { useI18n } from "@/i18n/i18n";

export default function HomeScreen() {
  //replaced the local demo filter with the houses this account can actually see.
  const { houses, loading, error, reload } = useHouses();
  const { user } = useAuth();
  const { t } = useI18n();
  const isSingle = houses.length === 1;
  const { width } = useWindowDimensions();
  const columns = isSingle
    ? 1
    : Math.min(3, Math.max(2, Math.floor((width - Spacing.four) / 280)));

  return (
    <ThemedView style={styles.page}>
      <SafeAreaView style={styles.safeArea} edges={["top"]}>
        <ScreenTransition>
          <FlatList
            key={`${columns}-${isSingle ? "single" : "grid"}`}
            data={houses}
            refreshing={loading}
            onRefresh={reload}
            numColumns={columns}
            keyExtractor={(house) => house.id}
            renderItem={({ item }) => (
              <View style={[styles.cell, { width: `${100 / columns}%` }]}>
                <HouseCard
                  house={item}
                  large={isSingle}
                  onPress={(house) =>
                    router.push({
                      //added this so refreshing a house on Pages loads an exported HTML page.
                      pathname: Platform.OS === "web" ? "/houses/details" : "/houses/[id]",
                      params: { id: house.id },
                    })
                  }
                />
              </View>
            )}
            ListHeaderComponent={
              <View>
                <ThemedText type="title" style={styles.header}>
                  {t("home.title").toUpperCase()}
                </ThemedText>
                {/* Managers and admins can create real Supabase houses. */}
                {canManageHouses(user?.role) && (
                  <Button
                    title={t("home.addHouse")}
                    onPress={() => router.push("/houses/new")}
                  />
                )}
                {error && houses.length > 0 && (
                  <View style={styles.refreshError}>
                    <ThemedText type="small" accessibilityRole="alert">{error}</ThemedText>
                    <Button title="Retry houses" variant="secondary" onPress={reload} />
                  </View>
                )}
              </View>
            }
            ListEmptyComponent={
              loading ? (
                <ActivityIndicator accessibilityLabel={t("qr.loadingHouses")} />
              ) : error ? (
                <View style={styles.empty}>
                  <ThemedText type="small" accessibilityRole="alert">
                    {error}
                  </ThemedText>
                  <Button title={t("qr.retryHouses")} onPress={reload} />
                </View>
              ) : (
                <ThemedText
                  type="small"
                  themeColor="textSecondary"
                  style={styles.empty}
                >
                  {t("home.noHouses")}
                </ThemedText>
              )
            }
            contentContainerStyle={styles.listContent}
          />
        </ScreenTransition>
      </SafeAreaView>
    </ThemedView>
  );
}

const styles = StyleSheet.create({
  page: {
    flex: 1,
    width: "100%",
  },
  safeArea: {
    flex: 1,
    width: "100%",
    maxWidth: Platform.OS === "web" ? DesktopContentWidth : MaxContentWidth,
    alignSelf: "center",
  },
  listContent: {
    paddingHorizontal: Spacing.two,
    paddingTop: TopTabInset,
    paddingBottom: BottomTabInset + Spacing.three,
  },
  header: {
    ...PageTitleSize,
    textAlign: "center",
    marginTop: Spacing.one,
    marginBottom: Spacing.three,
  },
  refreshError: {
    gap: Spacing.two,
    marginTop: Spacing.two,
  },
  cell: {
    padding: Spacing.two,
    gap: Spacing.two,
  },
  empty: {
    textAlign: "center",
    paddingVertical: Spacing.five,
  },
});
